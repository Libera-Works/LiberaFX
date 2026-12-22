using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    // Skeletal pose matrices: the editor batch and the animated Play Mode acceptance.
    public static partial class LiberaFxSourceBatchAcceptanceVerification
    {
        private const string SkeletalPlayActive = "LiberaFx.SourceBatchSkeletalPlay.Active";
        private const string SkeletalPlayFinished = "LiberaFx.SourceBatchSkeletalPlay.Finished";
        private const string SkeletalPlayExitCode = "LiberaFx.SourceBatchSkeletalPlay.ExitCode";
        private const string SkeletalPlayResultPath = "LiberaFx.SourceBatchSkeletalPlay.ResultPath";
        private const string SkeletalPlayAssetFolder = "Assets/LiberaFxSourcePlayModeAcceptance";
        private static readonly string[] SkeletalMatrixPorts =
        {
            "OwnerBoneLocal", "OwnerComponent", "OwnerWorld",
            "RegisteredBoneLocal", "RegisteredComponent", "RegisteredWorld"
        };
        private static readonly string[] SkeletalValidityPorts =
        {
            "OwnerBoneLocalValid", "OwnerComponentValid", "OwnerWorldValid",
            "RegisteredBoneLocalValid", "RegisteredComponentValid", "RegisteredWorldValid"
        };
        private static readonly Dictionary<string, LiberaFxGameIoEvent> skeletalPlayFrame =
            new Dictionary<string, LiberaFxGameIoEvent>(StringComparer.Ordinal);
        private static readonly HashSet<string> skeletalPlayMatrixSeen =
            new HashSet<string>(StringComparer.Ordinal);
        private static Rig skeletalPlayOwnerRig;
        private static Rig skeletalPlayRegisteredRig;
        private static LiberaFxEffect skeletalPlayComponent;
        private static Animation skeletalPlayOwnerAnimation;
        private static Animation skeletalPlayRegisteredAnimation;
        private static IDisposable skeletalPlayRegistration;
        private static string skeletalPlayError;
        private static int skeletalPlayPhase;
        private static int skeletalPlayFramesInPhase;
        private static int skeletalPlayEventFrame = -1;
        private static int skeletalPlayCommittedFrame = -1;
        private static float skeletalPlayStartTime;
        private static double skeletalPlayDeadline;
        private static float skeletalOwnerWorldMin;
        private static float skeletalOwnerWorldMax;
        private static float skeletalRegisteredWorldMin;
        private static float skeletalRegisteredWorldMax;
        private static bool skeletalPlayHasWorldSample;

        private static void SkeletalPlayModeChanged(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(SkeletalPlayActive, false)) return;
            if (state == PlayModeStateChange.EnteredPlayMode)
            {
                try { StartSkeletalPlayModeRuntime(); }
                catch (Exception error) { FinishSkeletalPlayMode(error); }
            }
            else if (state == PlayModeStateChange.ExitingPlayMode &&
                !SessionState.GetBool(SkeletalPlayFinished, false))
            {
                FinishSkeletalPlayMode(new InvalidOperationException(
                    "Play Mode exited before SOURCE pose and invalidation acceptance completed."));
            }
            else if (state == PlayModeStateChange.EnteredEditMode)
            {
                if (!SessionState.GetBool(SkeletalPlayFinished, false))
                    FinishSkeletalPlayMode(new InvalidOperationException(
                        "Play Mode ended without completing SOURCE pose acceptance."));
                var exitCode = SessionState.GetInt(SkeletalPlayExitCode, 2);
                SessionState.SetBool(SkeletalPlayActive, false);
                LiberaVerification.End(exitCode);
            }
        }

        private static Vector3? skeletalFirstMarkerPosition;
        private static bool skeletalMarkerMovementCaptured;

        private static void StartSkeletalPlayModeRuntime()
        {
            Require(Application.isPlaying,
                "SOURCE runtime acceptance must start after Unity entered actual Play Mode.");
            var owner = GameObject.Find("LIBERA FX SOURCE PlayMode owner");
            var registeredOwner = GameObject.Find("LIBERA FX SOURCE PlayMode registered target");
            Require(owner && registeredOwner, "The saved SOURCE PlayMode scene did not reload its target objects.");
            skeletalPlayOwnerRig = FindRig(owner);
            skeletalPlayRegisteredRig = FindRig(registeredOwner);
            skeletalPlayOwnerAnimation = owner.GetComponent<Animation>();
            skeletalPlayRegisteredAnimation = registeredOwner.GetComponent<Animation>();
            skeletalPlayComponent = owner.GetComponent<LiberaFxEffect>();
            Require(skeletalPlayOwnerAnimation && skeletalPlayRegisteredAnimation && skeletalPlayComponent,
                "The saved SOURCE scene lost its animation or effect components.");

            skeletalPlayFrame.Clear();
            skeletalPlayMatrixSeen.Clear();
            skeletalPlayError = null;
            skeletalPlayPhase = 0;
            skeletalPlayFramesInPhase = 0;
            skeletalPlayEventFrame = -1;
            skeletalPlayCommittedFrame = -1;
            skeletalPlayHasWorldSample = false;
            skeletalFirstMarkerPosition = null;
            skeletalMarkerMovementCaptured = false;
            skeletalOwnerWorldMin = skeletalRegisteredWorldMin = float.MaxValue;
            skeletalOwnerWorldMax = skeletalRegisteredWorldMax = float.MinValue;

            Require(skeletalPlayOwnerRig.target.isActiveAndEnabled &&
                skeletalPlayRegisteredRig.target.isActiveAndEnabled,
                "Saved targets were not active when the PlayMode scene loaded.");
            skeletalPlayRegistration = LiberaFxSkeletalPoseTarget.RegisterTarget(
                "hero.skeleton", skeletalPlayRegisteredRig.target);
            // #135: no camera renders this Play Mode scene until a marker capture, so the marker card would count as
            // unseen after 2 frames and keep its first transform; the bone-following check needs every frame built.
            skeletalPlayComponent.SkipUnseenDraws = false;
            skeletalPlayComponent.SignalReceived += SkeletalPlayGameIoEvent;
            skeletalPlayComponent.PropertyChanged += SkeletalPlayGameIoEvent;
            Application.logMessageReceived += SkeletalPlayLog;
            Require(skeletalPlayOwnerAnimation.Play() && skeletalPlayRegisteredAnimation.Play(),
                "The saved procedural AnimationClip did not start on both rigs.");
            Require(skeletalPlayComponent.Play() == NativeResult.Ok,
                "Compiler SOURCE package failed to start in Play Mode: " + skeletalPlayComponent.LastError);

            // Fixed steps and game time: the 1 s clip is sampled all the way round, also when editor frames are slow.
            Time.captureDeltaTime = 1f / 60f;
            skeletalPlayStartTime = Time.time;
            skeletalPlayDeadline = EditorApplication.timeSinceStartup + 45;
            EditorApplication.update += SkeletalPlayTick;
        }

        private static Rig FindRig(GameObject targetOwner)
        {
            var target = targetOwner.GetComponent<LiberaFxSkeletalPoseTarget>();
            var renderer = targetOwner.GetComponent<SkinnedMeshRenderer>();
            var root = targetOwner.transform.Find("Root");
            var hand = root != null ? root.Find("hand_r") : null;
            Require(target && renderer && renderer.sharedMesh && root && hand,
                "The serialized PlayMode skeleton rig is incomplete.");
            return new Rig(target, renderer, root, hand, renderer.sharedMesh);
        }

        private static void SkeletalPlayGameIoEvent(LiberaFxGameIoEvent item)
        {
            try
            {
                Require(item != null && item.InstanceId == 0 &&
                    item.ContainerId != null && item.ContainerId.All(value => value == 0),
                    "SOURCE OutputProperties were not emitted from the expected root scope.");
                if (skeletalPlayEventFrame != Time.frameCount)
                {
                    CommitSkeletalPlayFrame();
                    skeletalPlayEventFrame = Time.frameCount;
                }

                if (SkeletalMatrixPorts.Contains(item.Name, StringComparer.Ordinal))
                {
                    Require(item.Width == 16 && item.Values != null && item.Values.Length >= 16,
                        "SOURCE Matrix output '" + item.Name + "' did not contain 16 lanes.");
                    skeletalPlayMatrixSeen.Add(item.Name);
                    if (ShouldVerifySkeletalMatrix(item.Name))
                    {
                        VerifyLiveSkeletalMatrix(item, ExpectedSkeletalMatrix(item.Name));
                        if (item.Name == "OwnerWorld")
                        {
                            var x = (float)item.Values[3];
                            skeletalOwnerWorldMin = Mathf.Min(skeletalOwnerWorldMin, x);
                            skeletalOwnerWorldMax = Mathf.Max(skeletalOwnerWorldMax, x);
                            skeletalPlayHasWorldSample = true;
                        }
                        else if (item.Name == "RegisteredWorld")
                        {
                            var x = (float)item.Values[3];
                            skeletalRegisteredWorldMin = Mathf.Min(skeletalRegisteredWorldMin, x);
                            skeletalRegisteredWorldMax = Mathf.Max(skeletalRegisteredWorldMax, x);
                            skeletalPlayHasWorldSample = true;
                        }
                    }
                }
                else
                {
                    Require(SkeletalValidityPorts.Contains(item.Name, StringComparer.Ordinal),
                        "Unexpected SOURCE output port '" + item.Name + "'.");
                    Require(item.Width >= 1 && item.Values != null && item.Values.Length >= 1,
                        "SOURCE validity output '" + item.Name + "' did not contain a lane.");
                }
                skeletalPlayFrame[item.Name] = item;
            }
            catch (Exception error)
            {
                skeletalPlayError = error.ToString();
            }
        }

        private static bool ShouldVerifySkeletalMatrix(string name) =>
            skeletalPlayPhase == 0 ||
            skeletalPlayPhase == 1 && name.StartsWith("Owner", StringComparison.Ordinal);

        private static Matrix4x4 ExpectedSkeletalMatrix(string name)
        {
            var rig = name.StartsWith("Owner", StringComparison.Ordinal)
                ? skeletalPlayOwnerRig : skeletalPlayRegisteredRig;
            var world = rig.hand.localToWorldMatrix;
            if (name.EndsWith("BoneLocal", StringComparison.Ordinal))
            {
                Require(rig.hand.parent != null, "A BoneLocal SOURCE sample requires a bone parent.");
                return rig.hand.parent.worldToLocalMatrix * world;
            }
            if (name.EndsWith("Component", StringComparison.Ordinal))
                return rig.renderer.transform.worldToLocalMatrix * world;
            return world;
        }

        private static void VerifyLiveSkeletalMatrix(LiberaFxGameIoEvent item, Matrix4x4 expected)
        {
            for (var row = 0; row < 4; ++row)
            for (var column = 0; column < 4; ++column)
            {
                var lane = row * 4 + column;
                Require(Math.Abs(item.Values[lane] - expected[row, column]) < 0.0005,
                    "PlayMode OutputProperty '" + item.Name + "' lane " + lane +
                    " differed from the current animated Unity transform.");
            }
        }

        private static void CommitSkeletalPlayFrame()
        {
            if (skeletalPlayEventFrame < 0 ||
                skeletalPlayCommittedFrame == skeletalPlayEventFrame ||
                Time.frameCount <= skeletalPlayEventFrame)
                return;
            foreach (var name in SkeletalValidityPorts)
            {
                var expected = skeletalPlayPhase == 0 ||
                    skeletalPlayPhase == 1 && name.StartsWith("Owner", StringComparison.Ordinal);
                VerifyValidity(skeletalPlayFrame, name, expected);
            }
            skeletalPlayCommittedFrame = skeletalPlayEventFrame;
            ++skeletalPlayFramesInPhase;
        }

        private static void SkeletalPlayTick()
        {
            try
            {
                Require(Application.isPlaying, "SOURCE player-loop test left Play Mode unexpectedly.");
                Require(EditorApplication.timeSinceStartup < skeletalPlayDeadline,
                    "Timed out waiting for actual PlayMode SOURCE outputs in phase " + skeletalPlayPhase +
                    " after " + skeletalPlayFramesInPhase + " output frames.");
                Require(string.IsNullOrEmpty(skeletalPlayError), skeletalPlayError);
                CommitSkeletalPlayFrame();

                if (skeletalPlayPhase == 0 && skeletalPlayFramesInPhase > 0)
                {
                    var position = skeletalPlayOwnerRig.hand.position;
                    if (!skeletalFirstMarkerPosition.HasValue)
                    {
                        CaptureSkeletalMarker("first", visible: true);
                        skeletalFirstMarkerPosition = position;
                    }
                    else if (!skeletalMarkerMovementCaptured &&
                        Mathf.Abs(position.x - skeletalFirstMarkerPosition.Value.x) > 0.35f)
                    {
                        CaptureSkeletalMarker("moved", visible: true);
                        skeletalMarkerMovementCaptured = true;
                    }
                }

                if (skeletalPlayPhase == 0 && skeletalPlayFramesInPhase >= 8 &&
                    skeletalMarkerMovementCaptured && Time.time - skeletalPlayStartTime >= 1.2f)
                {
                    Require(skeletalPlayMatrixSeen.Count == SkeletalMatrixPorts.Length &&
                        skeletalPlayHasWorldSample &&
                        skeletalOwnerWorldMax - skeletalOwnerWorldMin > 0.3f &&
                        skeletalRegisteredWorldMax - skeletalRegisteredWorldMin > 0.3f,
                        "Both World SOURCE outputs did not follow real Animation player-loop samples.");
                    skeletalPlayRegistration.Dispose();
                    skeletalPlayRegistration = null;
                    AdvanceSkeletalPlayPhase();
                }
                else if (skeletalPlayPhase == 1 && skeletalPlayFramesInPhase >= 2)
                {
                    skeletalPlayOwnerRig.target.enabled = false;
                    AdvanceSkeletalPlayPhase();
                }
                // OutputProperty emits only on change. Once both targets are invalid,
                // there is no second frame of change events to wait for.
                else if (skeletalPlayPhase == 2 && skeletalPlayFramesInPhase >= 1)
                {
                    CaptureSkeletalMarker("unavailable", visible: false);
                    FinishSkeletalPlayMode(null);
                }
            }
            catch (Exception error)
            {
                FinishSkeletalPlayMode(error);
            }
        }

        private static void CaptureSkeletalMarker(string name, bool visible)
        {
            var renderer = skeletalPlayComponent.InspectDrawNodes().Single();
            var bonePosition = skeletalPlayOwnerRig.hand.position;
            if (visible)
            {
                Require(Vector3.Distance(renderer.worldMatrix.GetColumn(3), bonePosition) < 0.005f,
                    "The actual Model Draw transform did not follow the animated bone: draw " +
                    ((Vector3)renderer.worldMatrix.GetColumn(3)).ToString("F4") + ", bone " + bonePosition.ToString("F4") +
                    ", frame " + Time.frameCount + ", visibility " + string.Join(";", skeletalPlayComponent.InspectDrawVisibility()
                        .Select(entry => entry.kind + " " + entry.StateText + " built " + entry.built + " skipped " + entry.skipped)) + ".");
            }
            renderer.Submissions.Single().layer = 31;
            var cameraObject = new GameObject("SOURCE acceptance framebuffer camera");
            var camera = cameraObject.AddComponent<Camera>();
            var target = new RenderTexture(128, 128, 24, RenderTextureFormat.ARGB32);
            var pixels = new Texture2D(128, 128, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                camera.enabled = false;
                camera.orthographic = true;
                camera.orthographicSize = 2.5f;
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.cullingMask = 1 << 31;
                camera.transform.position = skeletalPlayOwnerRig.root.position + Vector3.back * 8;
                Require(target.Create(), "Could not create the SOURCE acceptance render target.");
                camera.targetTexture = target;
                camera.Render();
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0);
                pixels.Apply();
                LiberaTestCapture.Save(pixels, "pixels");
                var colors = pixels.GetPixels32();
                var count = 0;
                var sum = Vector2.zero;
                for (var index = 0; index < colors.Length; ++index)
                {
                    var color = colors[index];
                    if (color.r > 24 || color.g > 24 || color.b > 24)
                    {
                        ++count;
                        sum += new Vector2(index % target.width + 0.5f, index / target.width + 0.5f);
                    }
                }
                File.WriteAllBytes(Path.Combine(ProjectRoot, "source-batch-skeletal-" + name + ".png"),
                    pixels.EncodeToPNG());
                if (visible)
                {
                    var expected = (Vector2)camera.WorldToViewportPoint(bonePosition) * target.width;
                    Require(count >= 8 && Vector2.Distance(sum / count, expected) < 4,
                        "SOURCE marker pixels were not centered on the animated bone (" + count + " visible pixels).");
                }
                else
                {
                    Require(count == 0, "Invalid SOURCE left a visible marker in the framebuffer.");
                }
            }
            finally
            {
                RenderTexture.active = previous;
                Object.DestroyImmediate(cameraObject);
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(pixels);
            }
        }

        private static void AdvanceSkeletalPlayPhase()
        {
            ++skeletalPlayPhase;
            skeletalPlayFramesInPhase = 0;
            skeletalPlayEventFrame = -1;
            skeletalPlayCommittedFrame = -1;
        }

        private static void SkeletalPlayLog(string message, string stack, LogType type)
        {
            if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert)
                skeletalPlayError = message + Environment.NewLine + stack;
        }

        private static void FinishSkeletalPlayMode(Exception error)
        {
            if (SessionState.GetBool(SkeletalPlayFinished, false)) return;
            if (error == null && !string.IsNullOrEmpty(skeletalPlayError))
                error = new InvalidOperationException(skeletalPlayError);
            EditorApplication.update -= SkeletalPlayTick;
            Application.logMessageReceived -= SkeletalPlayLog;
            try
            {
                if (skeletalPlayComponent && skeletalPlayComponent.isActiveAndEnabled)
                    skeletalPlayComponent.Stop();
                skeletalPlayRegistration?.Dispose();
            }
            catch (Exception cleanupError)
            {
                if (error == null) error = cleanupError;
            }
            var resultPath = SessionState.GetString(SkeletalPlayResultPath, "");
            var exitCode = error == null ? 0 : 2;
            var result = error == null
                ? "PASS: actual Unity Play Mode; six Owner/Registered BoneLocal/Component/World matrices; marker framebuffer follows the animated bone and disappears on invalidation; Unity " + Application.unityVersion + "\n"
                : "FAIL\n" + error + "\n";
            File.WriteAllText(resultPath, result);
            if (error != null) Debug.LogException(error);
            SessionState.SetInt(SkeletalPlayExitCode, exitCode);
            SessionState.SetBool(SkeletalPlayFinished, true);
            if (EditorApplication.isPlaying) EditorApplication.isPlaying = false;
        }

        private static void ResetSkeletalPlayModeState()
        {
            skeletalPlayFrame.Clear();
            skeletalPlayMatrixSeen.Clear();
            skeletalPlayOwnerRig = null;
            skeletalPlayRegisteredRig = null;
            skeletalPlayComponent = null;
            skeletalPlayOwnerAnimation = null;
            skeletalPlayRegisteredAnimation = null;
            skeletalPlayRegistration = null;
            skeletalPlayError = null;
            skeletalPlayPhase = 0;
            skeletalPlayFramesInPhase = 0;
            skeletalPlayEventFrame = -1;
            skeletalPlayCommittedFrame = -1;
            skeletalPlayStartTime = 0;
            Time.captureDeltaTime = 0;
            skeletalPlayDeadline = 0;
            skeletalOwnerWorldMin = skeletalRegisteredWorldMin = float.MaxValue;
            skeletalOwnerWorldMax = skeletalRegisteredWorldMax = float.MinValue;
            skeletalPlayHasWorldSample = false;
        }

        public static void RunSkeletalPoseEditorBatch()
            {
                RequireIsolatedProject();
                var fixture = Environment.GetEnvironmentVariable("LIBERAFX_SKELETAL_FIXTURE");
                Require(Path.IsPathRooted(fixture ?? "") && File.Exists(fixture),
                    "Supply the compiler-produced AnimatedSkeletalSpaces.lfxp file.");

                typeof(LiberaFxSkeletalPoseTarget).GetMethod("InitializeMainThread",
                    BindingFlags.Static | BindingFlags.NonPublic).Invoke(null, null);
                var owner = new GameObject("Skeletal SOURCE owner target");
                owner.SetActive(false);
                var registeredOwner = new GameObject("Skeletal SOURCE registered target");
                registeredOwner.SetActive(false);
                Require(!owner.activeInHierarchy && !registeredOwner.activeInHierarchy,
                    "SOURCE test targets must be inactive before adding or configuring components.");
                var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var clip = new AnimationClip { name = "Isolated hand_r animation", legacy = true };
                LiberaFxEffect component = null;
                IDisposable registration = null;
                Rig ownerRig = null;
                Rig registeredRig = null;
                var events = new List<LiberaFxGameIoEvent>();
                try
                {
                    ownerRig = CreateRig(owner, "OwnerRig");
                    registeredRig = CreateRig(registeredOwner, "RegisteredRig");
                    ConfigureTarget(ownerRig.target, ownerRig.renderer, ownerRig.root);
                    ConfigureTarget(registeredRig.target, registeredRig.renderer, registeredRig.root);

                    clip.SetCurve("Root/hand_r", typeof(Transform), "m_LocalPosition.x",
                        AnimationCurve.Linear(0, 0.25f, 1, 1.25f));
                    package.SetPackageBytes(File.ReadAllBytes(fixture));
                    component = owner.AddComponent<LiberaFxEffect>();
                    Require(component.ConfigureForSession(package, bindings) == NativeResult.Ok,
                        "Could not configure the skeletal SOURCE package.");
                    var rate = typeof(LiberaFxEffect).GetField("timeScale",
                        BindingFlags.Instance | BindingFlags.NonPublic);
                    rate.SetValue(component, 1f);
                    component.SignalReceived += events.Add;
                    component.PropertyChanged += events.Add;

                    owner.transform.position = new Vector3(3, -2, 5);
                    owner.transform.rotation = Quaternion.Euler(12, 27, -8);
                    owner.transform.localScale = new Vector3(1.7f, 0.8f, 1.2f);
                    ownerRig.root.localPosition = new Vector3(0.5f, 0.25f, -0.75f);
                    ownerRig.root.localRotation = Quaternion.Euler(0, 18, 5);
                    registeredOwner.transform.position = new Vector3(-4, 6, 2);
                    registeredOwner.transform.rotation = Quaternion.Euler(-9, 41, 13);
                    registeredOwner.transform.localScale = new Vector3(0.65f, 1.4f, 0.9f);
                    registeredRig.root.localPosition = new Vector3(-0.2f, 0.8f, 0.1f);
                    registeredRig.root.localRotation = Quaternion.Euler(21, -6, 17);

                    owner.SetActive(true);
                    registeredOwner.SetActive(true);
                    var targetOnEnable = typeof(LiberaFxSkeletalPoseTarget).GetMethod("OnEnable",
                        BindingFlags.Instance | BindingFlags.NonPublic);
                    targetOnEnable.Invoke(ownerRig.target, null);
                    targetOnEnable.Invoke(registeredRig.target, null);
                    registration = LiberaFxSkeletalPoseTarget.RegisterTarget("hero.skeleton", registeredRig.target);
                    Require(component.Play() == NativeResult.Ok,
                        "The compiler SOURCE package failed to start: " + component.LastError);

                    var lateUpdate = typeof(LiberaFxEffect).GetMethod("LateUpdate",
                        BindingFlags.Instance | BindingFlags.NonPublic);
                    var elapsed = typeof(LiberaFxEffect).GetField("realElapsed",
                        BindingFlags.Instance | BindingFlags.NonPublic);
                    Require(lateUpdate != null && elapsed != null, "Could not locate the component's SOURCE publication hook.");

                    VerifyPoseAt(0);
                    var first = ReadFrame(events);
                    VerifyRig(first, "Owner", ownerRig);
                    VerifyRig(first, "Registered", registeredRig);
                    VerifyValidity(first, "OwnerBoneLocalValid", true);
                    VerifyValidity(first, "OwnerComponentValid", true);
                    VerifyValidity(first, "OwnerWorldValid", true);
                    VerifyValidity(first, "RegisteredBoneLocalValid", true);
                    VerifyValidity(first, "RegisteredComponentValid", true);
                    VerifyValidity(first, "RegisteredWorldValid", true);

                    VerifyPoseAt(1);
                    var second = ReadFrame(events);
                    VerifyRig(second, "Owner", ownerRig);
                    VerifyRig(second, "Registered", registeredRig);
                    VerifyValidity(second, "OwnerBoneLocalValid", true);
                    VerifyValidity(second, "OwnerComponentValid", true);
                    VerifyValidity(second, "OwnerWorldValid", true);
                    VerifyValidity(second, "RegisteredBoneLocalValid", true);
                    VerifyValidity(second, "RegisteredComponentValid", true);
                    VerifyValidity(second, "RegisteredWorldValid", true);
                    Require(Vector3.Distance(Translation(first["OwnerWorld"]), Translation(second["OwnerWorld"])) > 0.5f,
                        "Owner World SOURCE did not follow the sampled hand_r animation.");
                    Require(Vector3.Distance(Translation(first["RegisteredWorld"]), Translation(second["RegisteredWorld"])) > 0.5f,
                        "Registered World SOURCE did not follow the sampled hand_r animation.");

                    // Removing a registered key invalidates the existing pose lease,
                    // without invalidating the independent owner target.
                    registration.Dispose();
                    registration = null;
                    VerifyPoseAt(2);
                    var afterUnregister = ReadFrame(events);
                    VerifyValidity(afterUnregister, "OwnerWorldValid", true);
                    VerifyValidity(afterUnregister, "RegisteredWorldValid", false);
                    registration = LiberaFxSkeletalPoseTarget.RegisterTarget("hero.skeleton", registeredRig.target);
                    VerifyPoseAt(3);
                    VerifyValidity(ReadFrame(events), "RegisteredWorldValid", false);

                    // Replacing a target's registered bones invalidates its generation.
                    var replacementBone = new GameObject("hand_r replacement");
                    replacementBone.transform.SetParent(registeredRig.root, false);
                    registeredRig.renderer.bones = new[] { registeredRig.root, replacementBone.transform };
                    VerifyPoseAt(4);
                    var afterBoneChange = ReadFrame(events);
                    VerifyValidity(afterBoneChange, "OwnerWorldValid", true);
                    VerifyValidity(afterBoneChange, "RegisteredWorldValid", false);
                    Object.DestroyImmediate(replacementBone);

                    // Disabling the owner pose target likewise invalidates only its
                    // own leases; the registered target was already invalidated.
                    ownerRig.target.enabled = false;
                    VerifyPoseAt(5);
                    var afterOwnerDisable = ReadFrame(events);
                    VerifyValidity(afterOwnerDisable, "OwnerWorldValid", false);
                    VerifyValidity(afterOwnerDisable, "RegisteredWorldValid", false);

                    Require(component.Stop() == NativeResult.Ok, "Skeletal SOURCE cleanup Stop failed.");
                    File.WriteAllText(Path.Combine(ProjectRoot, "source-batch-skeletal-result.txt"),
                        "PASS: compiler SOURCE BoneLocal/Component/World owner+registered-key, two real AnimationClip samples, unregister/bone-change/disable invalidation; Edit Mode hook invocation (not Play Mode scheduling)\n");
                    Debug.Log("PASS source-batch skeletal pose SOURCE acceptance.");

                    void VerifyPoseAt(float time)
                    {
                        clip.SampleAnimation(owner, time);
                        clip.SampleAnimation(registeredOwner, time);
                        elapsed.SetValue(component, (double)time - Time.deltaTime);
                        lateUpdate.Invoke(component, null);
                        Require(string.IsNullOrEmpty(component.LastError),
                            "SOURCE frame failed at animation time " + time + ": " + component.LastError);
                    }
                }
                catch (Exception error)
                {
                    File.WriteAllText(Path.Combine(ProjectRoot, "source-batch-skeletal-result.txt"), "FAIL\n" + error);
                    Debug.LogException(error);
                    LiberaVerification.End(2);
                }
                finally
                {
                    registration?.Dispose();
                    if (component) component.Stop();
                    if (owner) { owner.SetActive(false); Object.DestroyImmediate(owner); }
                    if (registeredOwner) { registeredOwner.SetActive(false); Object.DestroyImmediate(registeredOwner); }
                    if (ownerRig?.mesh) Object.DestroyImmediate(ownerRig.mesh);
                    if (registeredRig?.mesh) Object.DestroyImmediate(registeredRig.mesh);
                    Object.DestroyImmediate(clip);
                    Object.DestroyImmediate(package);
                    Object.DestroyImmediate(bindings);
                }

                Rig CreateRig(GameObject targetOwner, string name)
                {
                    var root = new GameObject("Root");
                    root.transform.SetParent(targetOwner.transform, false);
                    var hand = new GameObject("hand_r");
                    hand.transform.SetParent(root.transform, false);
                    hand.transform.localPosition = new Vector3(0.25f, 0.1f, 0.3f);

                    var mesh = new Mesh { name = name + " isolated skinned test mesh" };
                    mesh.vertices = new[] { Vector3.zero, Vector3.right, Vector3.up };
                    mesh.triangles = new[] { 0, 1, 2 };
                    mesh.boneWeights = new[]
                    {
                        new BoneWeight { boneIndex0 = 1, weight0 = 1 },
                        new BoneWeight { boneIndex0 = 1, weight0 = 1 },
                        new BoneWeight { boneIndex0 = 1, weight0 = 1 }
                    };
                    var renderer = targetOwner.AddComponent<SkinnedMeshRenderer>();
                    renderer.sharedMesh = mesh;
                    renderer.bones = new[] { root.transform, hand.transform };
                    renderer.rootBone = root.transform;
                    mesh.bindposes = new[]
                    {
                        root.transform.worldToLocalMatrix * targetOwner.transform.localToWorldMatrix,
                        hand.transform.worldToLocalMatrix * targetOwner.transform.localToWorldMatrix
                    };
                    var target = targetOwner.AddComponent<LiberaFxSkeletalPoseTarget>();
                    target.enabled = false;
                    return new Rig(target, renderer, root.transform, hand.transform, mesh);
                }

                void ConfigureTarget(LiberaFxSkeletalPoseTarget target, SkinnedMeshRenderer renderer, Transform root)
                {
                    var serialized = new SerializedObject(target);
                    serialized.FindProperty("skinnedMesh").objectReferenceValue = renderer;
                    serialized.FindProperty("skeletonRoot").objectReferenceValue = root;
                    serialized.ApplyModifiedPropertiesWithoutUndo();
                    target.enabled = true;
                }

                void VerifyRig(Dictionary<string, LiberaFxGameIoEvent> frame, string prefix, Rig rig)
                {
                    var world = rig.hand.localToWorldMatrix;
                    VerifyMatrix(frame, prefix + "BoneLocal", rig.hand.parent.worldToLocalMatrix * world);
                    VerifyMatrix(frame, prefix + "Component", rig.renderer.transform.worldToLocalMatrix * world);
                    VerifyMatrix(frame, prefix + "World", world);
                }

                static Vector3 Translation(LiberaFxGameIoEvent item) =>
                    new Vector3((float)item.Values[3], (float)item.Values[7], (float)item.Values[11]);
            }

        public static void RunSkeletalPosePlayModeAcceptance()
        {
            RequireIsolatedProject();
            Require(!EditorApplication.isPlayingOrWillChangePlaymode,
                "The isolated Editor must begin this acceptance run outside Play Mode.");
            var fixture = Environment.GetEnvironmentVariable("LIBERAFX_SKELETAL_FIXTURE");
            Require(Path.IsPathRooted(fixture ?? "") && File.Exists(fixture),
                "Supply the compiler-produced AnimatedSkeletalRender.lfxp file.");
            var resultPath = Path.Combine(ProjectRoot, "source-batch-skeletal-playmode-result.txt");

            try
            {
                Require(!AssetDatabase.IsValidFolder(SkeletalPlayAssetFolder),
                    "Refusing to overwrite an existing Play Mode acceptance asset folder.");
                AssetDatabase.CreateFolder("Assets", "LiberaFxSourcePlayModeAcceptance");
                var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                var owner = new GameObject("LIBERA FX SOURCE PlayMode owner");
                owner.SetActive(false);
                var registeredOwner = new GameObject("LIBERA FX SOURCE PlayMode registered target");
                registeredOwner.SetActive(false);
                var clip = new AnimationClip
                {
                    name = "SOURCE PlayMode animated hand_r",
                    legacy = true,
                    frameRate = 60,
                    wrapMode = WrapMode.Loop
                };
                clip.SetCurve("Root/hand_r", typeof(Transform), "m_LocalPosition.x",
                    AnimationCurve.Linear(0, 0.25f, 1, 1.25f));
                AssetDatabase.CreateAsset(clip, SkeletalPlayAssetFolder + "/HandMotion.anim");

                var ownerRig = CreatePersistentRig(owner, "OwnerRig");
                var registeredRig = CreatePersistentRig(registeredOwner, "RegisteredRig");
                owner.transform.position = new Vector3(3, -2, 5);
                owner.transform.rotation = Quaternion.Euler(12, 27, -8);
                owner.transform.localScale = new Vector3(1.7f, 0.8f, 1.2f);
                ownerRig.root.localPosition = new Vector3(0.5f, 0.25f, -0.75f);
                ownerRig.root.localRotation = Quaternion.Euler(0, 18, 5);
                registeredOwner.transform.position = new Vector3(-4, 6, 2);
                registeredOwner.transform.rotation = Quaternion.Euler(-9, 41, 13);
                registeredOwner.transform.localScale = new Vector3(0.65f, 1.4f, 0.9f);
                registeredRig.root.localPosition = new Vector3(-0.2f, 0.8f, 0.1f);
                registeredRig.root.localRotation = Quaternion.Euler(21, -6, 17);
                AddAnimation(owner, clip);
                AddAnimation(registeredOwner, clip);

                var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                package.name = "Compiler AnimatedSkeletalSpaces SOURCE package";
                package.SetPackageBytes(File.ReadAllBytes(fixture));
                AssetDatabase.CreateAsset(package, SkeletalPlayAssetFolder + "/SkeletalPackage.asset");
                var markerMesh = Resources.GetBuiltinResource<Mesh>("Cube.fbx");
                var markerShader = Shader.Find("Unlit/Color");
                Require(markerMesh && markerShader && markerShader.isSupported, "The SOURCE marker requires Cube and Unlit/Color.");
                var markerMaterial = new Material(markerShader);
                AssetDatabase.CreateAsset(markerMaterial, SkeletalPlayAssetFolder + "/SkeletalMarker.mat");
                var bindings = CreateBindings("/Engine/BasicShapes/Cube.Cube", markerMesh, markerMaterial);
                bindings.name = "SOURCE PlayMode bindings";
                AssetDatabase.CreateAsset(bindings, SkeletalPlayAssetFolder + "/SkeletalBindings.asset");

                var component = owner.AddComponent<LiberaFxEffect>();
                var serializedComponent = new SerializedObject(component);
                serializedComponent.FindProperty("package").objectReferenceValue = package;
                serializedComponent.FindProperty("engineBindings").objectReferenceValue = bindings;
                serializedComponent.FindProperty("playOnEnable").boolValue = false;
                serializedComponent.ApplyModifiedPropertiesWithoutUndo();
                Require(!owner.activeInHierarchy && !registeredOwner.activeInHierarchy,
                    "SOURCE target and effect references must be configured before activation.");
                owner.SetActive(true);
                registeredOwner.SetActive(true);
                Require(EditorSceneManager.SaveScene(scene,
                    SkeletalPlayAssetFolder + "/SkeletalPoseAcceptance.unity"),
                    "Could not save the persistent SOURCE acceptance scene.");
                AssetDatabase.SaveAssets();
                AssetDatabase.Refresh();

                ResetSkeletalPlayModeState();
                SessionState.SetString(SkeletalPlayResultPath, resultPath);
                SessionState.SetBool(SkeletalPlayFinished, false);
                SessionState.SetInt(SkeletalPlayExitCode, 2);
                SessionState.SetBool(SkeletalPlayActive, true);
                EditorApplication.delayCall += () =>
                {
                    if (SessionState.GetBool(SkeletalPlayActive, false))
                        EditorApplication.isPlaying = true;
                };

                Rig CreatePersistentRig(GameObject targetOwner, string name)
                {
                    var root = new GameObject("Root");
                    root.transform.SetParent(targetOwner.transform, false);
                    var hand = new GameObject("hand_r");
                    hand.transform.SetParent(root.transform, false);
                    hand.transform.localPosition = new Vector3(0.25f, 0.1f, 0.3f);

                    var mesh = new Mesh { name = name + " persistent SOURCE skinned mesh" };
                    mesh.vertices = new[] { Vector3.zero, Vector3.right, Vector3.up };
                    mesh.triangles = new[] { 0, 1, 2 };
                    mesh.boneWeights = new[]
                    {
                        new BoneWeight { boneIndex0 = 1, weight0 = 1 },
                        new BoneWeight { boneIndex0 = 1, weight0 = 1 },
                        new BoneWeight { boneIndex0 = 1, weight0 = 1 }
                    };
                    mesh.bindposes = new[]
                    {
                        root.transform.worldToLocalMatrix * targetOwner.transform.localToWorldMatrix,
                        hand.transform.worldToLocalMatrix * targetOwner.transform.localToWorldMatrix
                    };
                    AssetDatabase.CreateAsset(mesh,
                        SkeletalPlayAssetFolder + "/" + name + "Mesh.asset");
                    var renderer = targetOwner.AddComponent<SkinnedMeshRenderer>();
                    renderer.sharedMesh = mesh;
                    renderer.bones = new[] { root.transform, hand.transform };
                    renderer.rootBone = root.transform;
                    var target = targetOwner.AddComponent<LiberaFxSkeletalPoseTarget>();
                    target.enabled = false;
                    var serializedTarget = new SerializedObject(target);
                    serializedTarget.FindProperty("skinnedMesh").objectReferenceValue = renderer;
                    serializedTarget.FindProperty("skeletonRoot").objectReferenceValue = root.transform;
                    serializedTarget.ApplyModifiedPropertiesWithoutUndo();
                    target.enabled = true;
                    return new Rig(target, renderer, root.transform, hand.transform, mesh);
                }

                void AddAnimation(GameObject targetOwner, AnimationClip sourceClip)
                {
                    var animation = targetOwner.AddComponent<Animation>();
                    animation.playAutomatically = false;
                    animation.clip = sourceClip;
                    animation.cullingType = AnimationCullingType.AlwaysAnimate;
                    animation.wrapMode = WrapMode.Loop;
                }
            }
            catch (Exception error)
            {
                var message = "FAIL\n" + error;
                File.WriteAllText(resultPath, message);
                Debug.LogException(error);
                SessionState.SetBool(SkeletalPlayActive, false);
                LiberaVerification.End(2);
            }
        }
    }
}
