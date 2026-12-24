"""Writes the figure of the samples (#449), a jointed doll without a face: Humanoid.glb with a sword and the movements Idle, Walk, SwordSwing, SwordCombo and Cast.

The shape, the bones, the weights and the movements Idle, Walk and Cast are made here, from numbers. The two sword movements are taken over from a library
of movements that is free for everybody (CC0) and not in this repository: HumanoidModel/README.md says where it is and what is taken.
Usage: blender --background --factory-startup --python-exit-code 3 --python Tools/Write-HumanoidModel.py -- <the folder to write to> <UAL2_Standard_RM.glb> [<folder for Unity>]
The third folder gets Humanoid.fbx, the same figure for Unity, which reads no glTF by itself, and the ground of the scene, Ground.fbx.

The figure is 1.8 m tall. In these scripts X is its left, -Y its front and Z is up; the files have Y up and look along +Z, as glTF says.
A pose is written as the turn of each bone since the resting pose, in the axes of the figure, so no line here depends on how a bone is rolled.
HumanoidModel/figure.py has the bones and shapes, rig.py makes a pose, movements.py says how the figure moves, transfer.py takes the sword movements over.

There are 60 keys a second. Idle and Walk are loops. SwordSwing, SwordCombo and Cast begin and end in the first pose of Idle, so they join.
The sword movements go forwards: the bone 'root' travels with the figure, and the extras of the clip say how far (travel, metres) and when it hits (hits, seconds).
HumanoidModel/events.py adds the ranges of the trail, the landings of the feet, and the scene that the samples of all engines play.
Walk stays on its place: the ground runs back with WALK_SPEED, and so must whoever moves the figure.
The script measures what it made (feet, legs, the ground, the way of the blade) and fails when a foot slides or a leg is torn.
"""
import json
import math
import struct
import sys
from pathlib import Path

import bpy
from mathutils import Matrix, Vector

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from HumanoidModel.events import BLADE, SHOW, notes as events_of
from HumanoidModel.figure import MATERIALS, Skeleton, figure, sword
from HumanoidModel.movements import RATE, WALK_SPEED, frames
from HumanoidModel.rig import Figure
from HumanoidModel.transfer import CLIPS, Library, sword_frames

MOVEMENTS = ("Idle", "Walk", "SwordSwing", "SwordCombo", "Cast")
SLIDES = {"Idle": 0.02, "Walk": 0.02}  # m/s; 0.2 for the others


# ---- What was made, measured ----------------------------------------------------------------------------------------------------

def places(bones, turned, hips):
    place = {"root": Vector((0, 0, 0)), "hips": hips}
    for name in bones.order[2:]:
        parent = bones.parent[name]
        place[name] = place[parent] + turned[parent] @ (bones.head[name] - bones.head[parent])
    return place


def measure(bones, shape, name, movement, stretch):
    """Fails when a foot slides, goes through the ground or a leg is too short. Gives a line of numbers."""
    soles = [(next(iter(weights)), point) for point, weights in zip(shape.points, shape.weights) if next(iter(weights))[:4] in ("foot", "toes")]
    ground = WALK_SPEED / RATE if name == "Walk" else 0.0
    lowest, slide, fastest, before, before_tip = 1.0, 0.0, 0.0, None, None
    for turned, hips, *_ in movement:
        place = places(bones, turned, hips)
        now = [place[bone] + turned[bone] @ (point - bones.head[bone]) for bone, point in soles]
        lowest = min(lowest, min(point.z for point in now))
        if before:
            for end in ("_l", "_r"):
                # The points that carry the foot: on the ground in both frames.
                carried = [b - a for (bone, _), a, b in zip(soles, before, now) if bone.endswith(end) and a.z < 0.002 and b.z < 0.002]
                if carried:
                    slide = max(slide, min(math.hypot(step.x, step.y - ground) for step in carried) * RATE)
        tip = place["weapon_tip_r"]
        if before_tip:
            fastest = max(fastest, (tip - before_tip).length * RATE)
        lowest = min(lowest, tip.z)
        before, before_tip = now, tip
    legs = max(value for what, value in stretch.items() if what.startswith("leg"))
    arms = max(((value, what) for what, value in stretch.items() if what.startswith("arm")), default=None)  # the sword movements turn the arms, nothing reaches
    line = f"{name}: {len(movement) - 1} frames, {(len(movement) - 1) / RATE:.3f} s; foot slides {slide * 1000:.1f} mm/s at most; lowest point {lowest * 1000:.1f} mm; " \
           f"legs {legs:.3f}{f' and arms {arms[0]:.3f} ({arms[1]})' if arms else ''} of their length; tip of the blade {fastest:.1f} m/s"
    print(line)
    # A foot that is just put down or lifted may move for one frame while it still touches.
    if slide > SLIDES.get(name, 0.2) or lowest < -0.006 or legs > 0.9995:
        raise SystemExit("The movement is wrong: " + line)


# ---- Into Blender and out -------------------------------------------------------------------------------------------------------

def mesh_object(title, shape, materials):
    mesh = bpy.data.meshes.new(title)
    mesh.from_pydata([tuple(point) for point in shape.points], [], shape.faces)
    used = sorted(set(shape.materials))
    for material in used:
        mesh.materials.append(materials[material])
    mesh.polygons.foreach_set("material_index", [used.index(material) for material in shape.materials])
    mesh.polygons.foreach_set("use_smooth", [True] * len(mesh.polygons))
    mesh.set_sharp_from_angle(angle=math.radians(38))
    mesh.validate()
    made = bpy.data.objects.new(title, mesh)
    bpy.context.collection.objects.link(made)
    return made


def sole(bones, shape, pose, end):
    """The points under a foot in one pose."""
    turned, hips, *_ = pose
    place = places(bones, turned, hips)
    found = ((next(iter(weights)), point) for point, weights in zip(shape.points, shape.weights))
    return [place[bone] + turned[bone] @ (point - bones.head[bone]) for bone, point in found if bone in ("foot" + end, "toes" + end)]


def build(path, library, fbx=None):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.fps = RATE
    bones = Skeleton()
    shape = figure(bones)
    materials = []
    for title, colour, metal, rough in MATERIALS:
        material = bpy.data.materials.new(title)
        surface = next(node for node in material.node_tree.nodes if node.type == "BSDF_PRINCIPLED")
        surface.inputs["Base Color"].default_value = (*colour, 1)
        surface.inputs["Metallic"].default_value = metal
        surface.inputs["Roughness"].default_value = rough
        material.use_backface_culling = True
        materials.append(material)

    armature = bpy.data.armatures.new("Humanoid")
    rig = bpy.data.objects.new("Humanoid", armature)
    rig["walk_speed"] = WALK_SPEED
    bpy.context.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="EDIT")
    for name in bones.order:
        bone = armature.edit_bones.new(name)
        bone.head, bone.tail = bones.head[name], bones.tail[name]
        bone.align_roll(bones.toward[name])
        if bones.parent[name]:
            bone.parent = armature.edit_bones[bones.parent[name]]
        bone.use_deform = not name.startswith(("root", "weapon"))
    bpy.ops.object.mode_set(mode="OBJECT")

    skin = mesh_object("HumanoidBody", shape, materials)
    groups = {name: skin.vertex_groups.new(name=name) for name in bones.order if armature.bones[name].use_deform}
    for number, weights in enumerate(shape.weights):
        for bone, weight in weights.items():
            if weight > 0:
                groups[bone].add([number], weight, "REPLACE")
    skin.parent = rig
    skin.modifiers.new("Skeleton", "ARMATURE").object = rig

    blade = mesh_object("Sword", sword(), materials)
    blade.parent, blade.parent_type, blade.parent_bone = rig, "BONE", "weapon_r"
    # A child of a bone begins at the bone's tail. The file turns every mesh to Y up; turned before, the sword's node stands unturned in its socket.
    blade.data.transform(Matrix.Rotation(math.radians(90), 4, "X"))
    blade.matrix_basis = Matrix.Rotation(math.radians(-90), 4, "X")
    blade.matrix_parent_inverse = Matrix.Translation((0, -armature.bones["weapon_r"].length, 0))

    rest = {name: armature.bones[name].matrix_local.to_3x3() for name in bones.order}
    for name in bones.order:
        rig.pose.bones[name].rotation_mode = "QUATERNION"
    rig.animation_data_create()
    maker, notes = Figure(bones), {}
    idle = frames(maker, "Idle")[0]
    for title in MOVEMENTS:
        movement, plan = sword_frames(maker, library, title, idle, RATE) if title in CLIPS else (frames(maker, title), {})
        measure(bones, shape, title, movement, maker.stretch)
        action(rig, bones, rest, title, movement)
        tips = [places(bones, turned, hips)["weapon_tip_r"] for turned, hips, *_ in movement]
        notes[title] = events_of(title, movement, lambda pose, end: sole(bones, shape, pose, end), tips, plan.get("hits", ()), RATE)
        if "travel" in plan:  # in the axes of the file: X to its left, Z to the front; the bone 'root' goes this way
            notes[title] |= {"travel": [round(plan["travel"][0], 4), 0.0, round(-plan["travel"][1], 4)], "hits": [round(hit, 4) for hit in plan["hits"]]}
    scene.frame_start, scene.frame_end = 0, RATE * 4

    triangles = [sum(len(polygon.vertices) - 2 for polygon in one.data.polygons) for one in (skin, blade)]
    bpy.ops.export_scene.gltf(filepath=str(path), export_format="GLB", export_yup=True, export_skins=True, export_influence_nb=4, export_all_influences=False,
        export_def_bones=False, export_animations=True, export_animation_mode="NLA_TRACKS", export_force_sampling=True, export_frame_step=1, export_optimize_animation_size=True,
        export_rest_position_armature=True, export_texcoords=False, export_extras=True, export_apply=False, export_morph=False, export_cameras=False, export_lights=False)
    note(path, notes)
    print(f"{path}: {path.stat().st_size} bytes, {triangles[0]} triangles and {triangles[1]} of the weapon, {len(skin.data.vertices)} vertices, {len(bones.order)} bones")
    if fbx:
        # Every movement is a take named after it.
        for track in rig.animation_data.nla_tracks:
            track.mute = False
        export_fbx(fbx / "Humanoid.fbx", bake_anim=True, bake_anim_use_nla_strips=True, bake_anim_use_all_actions=False, bake_anim_use_all_bones=True,
            bake_anim_force_startend_keying=True, bake_anim_step=1.0, bake_anim_simplify_factor=0.02)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.mesh.primitive_plane_add(size=400)  # its end stays out of the picture
        dark = bpy.data.materials.new("Ground")
        surface = next(node for node in dark.node_tree.nodes if node.type == "BSDF_PRINCIPLED")
        surface.inputs["Base Color"].default_value = (0.02, 0.017, 0.014, 1)  # dark, so that the dust shows
        surface.inputs["Roughness"].default_value = 1
        bpy.context.object.name = "Ground"
        bpy.context.object.data.materials.append(dark)
        export_fbx(fbx / "Ground.fbx", bake_anim=False)


def export_fbx(path, **movement):
    """For Unity. Without bones at the ends of the chains, which the exporter would invent."""
    bpy.ops.export_scene.fbx(filepath=str(path), object_types={"ARMATURE", "MESH"}, mesh_smooth_type="FACE", add_leaf_bones=False, apply_scale_options="FBX_SCALE_ALL", **movement)
    print(f"{path}: {path.stat().st_size} bytes")


def action(rig, bones, rest, title, movement):
    made = bpy.data.actions.new(title)
    slot = made.slots.new(id_type="OBJECT", name="Humanoid")
    channels = made.layers.new("Movement").strips.new(type="KEYFRAME").channelbag(slot, ensure=True)
    values = {}
    before = {}
    for turned, hips, *moved_root in movement:
        for name in bones.order[1:]:
            parent = bones.parent[name]
            own = (rest[name].transposed() @ turned[parent].transposed() @ turned[name] @ rest[name]).to_quaternion()
            if name in before and own.dot(before[name]) < 0:
                own.negate()
            before[name] = own
            for part in range(4):
                values.setdefault((name, "rotation_quaternion", part), []).append(own[part])
        root = moved_root[0] if moved_root else Vector((0, 0, 0))
        moved = rest["hips"].transposed() @ (hips - root - bones.head["hips"])
        if moved_root:
            for part, value in enumerate(rest["root"].transposed() @ root):
                values.setdefault(("root", "location", part), []).append(value)
        for part in range(3):
            values.setdefault(("hips", "location", part), []).append(moved[part])
    for (name, what, part), numbers in values.items():
        curve = channels.fcurves.new(f'pose.bones["{name}"].{what}', index=part)
        curve.keyframe_points.add(len(numbers))
        curve.keyframe_points.foreach_set("co", [number for frame, value in enumerate(numbers) for number in (frame, value)])
        for key in curve.keyframe_points:
            key.interpolation = "LINEAR"
        curve.update()
    track = rig.animation_data.nla_tracks.new()
    track.name = title
    strip = track.strips.new(title, 0, made)
    strip.action_slot = slot
    track.mute = True


def note(path, notes):
    """Writes the extras of the clips and of the scene into the file: the exporter leaves them out when it makes clips of tracks."""
    data = path.read_bytes()
    size = struct.unpack_from("<I", data, 12)[0]
    document = json.loads(data[20:20 + size])
    for clip in document["animations"]:
        if notes.get(clip["name"]):
            clip["extras"] = notes[clip["name"]]
    document["scenes"][0]["extras"] = {"blade": BLADE, "show": SHOW}
    text = json.dumps(document, separators=(",", ":"), ensure_ascii=False).encode()
    text += b" " * (-len(text) % 4)
    rest = data[20 + size:]
    path.write_bytes(data[:8] + struct.pack("<III", 20 + len(text) + len(rest), len(text), 0x4E4F534A) + text + rest)


if __name__ == "__main__":
    arguments = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if len(arguments) not in (2, 3):
        raise SystemExit("Give the folder to write to, the library's UAL2_Standard_RM.glb and perhaps the folder for Unity after --")
    build(Path(arguments[0]).resolve() / "Humanoid.glb", Library(Path(arguments[1]).resolve()), Path(arguments[2]).resolve() if len(arguments) == 3 else None)
