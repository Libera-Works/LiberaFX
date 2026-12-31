#if NET8_0
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;

namespace LiberaFx.Unity.Tests
{
    /// <summary>#574: what every method of a host answers to a wrong call: null, an array of a wrong length, instance 0, a name that nobody
    /// has, a host that is gone. InteropAnswers.txt keeps the answers, as games may rely on them: a few lines for each method.
    /// LIBERAFX_INTEROP_ANSWERS=&lt;file&gt; writes the table; LIBERAFX_INTEROP_ANSWERS_ALL=&lt;file&gt; one of all combinations, to compare two versions.</summary>
    internal static class InteropAnswers
    {
        // Not calls of Core, or calls that hand a host over.
        private static readonly HashSet<string> Left = new HashSet<string> { "Dispose", "GiveToPlayer", "UseNamesOf", "MakeEvent", "GetEventPort", "Finalize",
            "GpuPayload", "RenderDescription", "get_Core" }; // no answers but objects, with destructors of their own
        private const int Most = 6000; // combinations of one method

        internal static string Table(string[] packages, bool all)
        {
            var text = new StringBuilder();
            foreach (var package in packages)
            {
                text.Append("# ").Append(Path.GetFileName(package)).Append('\n');
                var methods = typeof(NativeInstance.NativeSpawnableHostBase).GetMethods(BindingFlags.Instance | BindingFlags.Static | BindingFlags.Public |
                    BindingFlags.NonPublic | BindingFlags.DeclaredOnly).Where(method => (method.IsPublic || method.IsAssembly) && !Left.Contains(method.Name));
                foreach (var method in methods.OrderBy(Signature, StringComparer.Ordinal)) Ask(File.ReadAllBytes(package), method, all, text);
            }
            return text.ToString();
        }

        private static string Signature(MethodInfo method) => method.Name + "(" + string.Join(", ", method.GetParameters().Select(item =>
            (item.IsOut ? "out " : item.ParameterType.IsByRef ? "ref " : "") + item.ParameterType.Name.TrimEnd('&') + " " + item.Name)) + ")";

        private static void Ask(byte[] package, MethodInfo method, bool all, StringBuilder text)
        {
            using var host = new NativeSpawnableHost(package);
            host.Advance(0, 0);
            host.FireGameSignal("spawn");
            byte[] container = null;
            ulong instance = 0;
            while (host.PopEvent(out var spawned) == NativeResult.Ok && spawned != null) (container, instance) = (spawned.ContainerId.ToArray(), spawned.InstanceId);
            container ??= host.GetTemplateId(0, out var first) == NativeResult.Ok ? first : Bytes(16);
            host.GetGameIoPortName(0, out var port);
            host.GetInstanceTarget(container, instance, out var generation);
            var parameters = method.GetParameters();
            var choices = parameters.Select(item => Choices(item, container, instance, generation, port)).ToArray();
            text.Append(Signature(method)).Append('\n');
            if (all)
            {
                var chosen = new int[choices.Length];
                for (var count = 0; count < Most; ++count)
                {
                    Call(host, method, choices, chosen, text);
                    var at = choices.Length - 1;
                    while (at >= 0 && ++chosen[at] == choices[at].Length) chosen[at--] = 0;
                    if (at < 0) break;
                }
            }
            else Differences(host, method, choices, "", text);
            host.Dispose();
            Differences(host, method, choices, "gone: ", text);
        }

        // One line for each answer: the arguments that alone lead to it, while all others are the first of their choices.
        private static void Differences(NativeSpawnableHost host, MethodInfo method, (string name, Func<object> make)[][] choices, string state, StringBuilder text)
        {
            var answers = new List<(string answer, List<string> arguments)>();
            void Add(int at, int choice)
            {
                var chosen = new int[choices.Length];
                if (choice > 0) chosen[at] = choice;
                var line = new StringBuilder();
                Call(host, method, choices, chosen, line);
                var answer = line.ToString().Split(new[] { " -> " }, 2, StringSplitOptions.None)[1].TrimEnd('\n');
                var known = answers.FindIndex(item => item.answer == answer);
                if (known < 0) { known = answers.Count; answers.Add((answer, new List<string>())); }
                answers[known].arguments.Add(choice > 0 ? choices[at][choice].name : "(" + string.Join(", ", choices.Select(item => item[0].name).Where(name => name.Length > 0)) + ")");
            }
            Add(0, 0);
            for (var at = 0; at < choices.Length; ++at)
                for (var choice = 1; choice < choices[at].Length; ++choice) Add(at, choice);
            foreach (var (answer, arguments) in answers) text.Append("  ").Append(state).Append(answer).Append(" <- ").Append(string.Join("; ", arguments)).Append('\n');
        }

        private static unsafe void Call(NativeSpawnableHost host, MethodInfo method, (string name, Func<object> make)[][] choices, int[] chosen, StringBuilder text)
        {
            var values = chosen.Select((choice, at) => choices[at][choice].make()).ToArray();
            string answer;
            fixed (double* room = new double[4096])
            {
                for (var at = 0; at < values.Length; ++at)
                    if (method.GetParameters()[at].ParameterType.IsPointer) values[at] = Pointer.Box(room, method.GetParameters()[at].ParameterType);
                try
                {
                    var result = method.Invoke(host, values);
                    answer = method.Name.Contains("Handle", StringComparison.Ordinal) && result is ulong handle ? Known(handle) : Show(result, 0);
                }
                catch (TargetInvocationException error) { answer = error.InnerException is ObjectDisposedException ? "disposed" : error.InnerException.GetType().Name + ": " + error.InnerException.Message.Replace("\r\n", " ").Replace('\n', ' '); }
            }
            text.Append("  ").Append(string.Join(", ", chosen.Select((choice, at) => choices[at][choice].name).Where(name => name.Length > 0))).Append(" -> ").Append(answer);
            foreach (var (value, item) in values.Zip(method.GetParameters()))
                if (item.ParameterType.IsByRef) text.Append(", ").Append(item.Name).Append(' ').Append(value switch
                {
                    ulong number when item.Name == "generation" => Known(number),
                    byte[] id when item.Name == "containerId" && id.Any(part => part != 0) => "Byte[" + id.Length + "] known", // another one in each build of the fixture
                    _ => Show(value, 0)
                });
            text.Append('\n');
        }

        // A handle or a generation counts what the process made before, so its number is another one in the next run.
        private static string Known(ulong value) => value == 0 ? "0" : "known";

        private static string Show(object value, int depth)
        {
            if (value == null) return "null";
            if (value is IFormattable number) return number.ToString(null, CultureInfo.InvariantCulture);
            if (value is string || value is bool) return "'" + value + "'";
            if (value is Array array) return value.GetType().GetElementType().Name + "[" + array.Length + "]" +
                (array.Length <= 32 && depth < 2 ? "{" + string.Join(" ", array.Cast<object>().Select(item => Show(item, depth + 1))) + "}" : "");
            if (depth > 2 || value is Pointer) return "";
            var type = value.GetType();
            if (type.Name.Contains("FixedBuffer")) return "..";
            return type.Name + "{" + string.Join(" ", type.GetFields(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic).Where(field => !Ours(field.Name))
                .Select(field => Show(field.GetValue(value), depth + 1))) + "}";
        }
        // A handle or a time that is another one in the next run.
        private static bool Ours(string field) => field.Contains("handle", StringComparison.OrdinalIgnoreCase) || field.Contains("Nanoseconds", StringComparison.OrdinalIgnoreCase) || field.EndsWith("Ns", StringComparison.Ordinal);

        private static byte[] Bytes(int length, byte value = 0) => Enumerable.Repeat(value, length).ToArray();

        private static (string, Func<object>)[] Choices(ParameterInfo item, byte[] container, ulong instance, ulong generation, string port)
        {
            var type = item.ParameterType;
            if (type.IsPointer) return new (string, Func<object>)[] { ("", () => null) };
            if (item.IsOut) return new (string, Func<object>)[] { ("", () => null) };
            if (type.IsByRef) type = type.GetElementType();
            (string, Func<object>)[] Lengths<T>(params int[] lengths) => lengths.Select(length => (item.Name + "[" + length + "]", (Func<object>)(() => new T[length])))
                .Append((item.Name + " null", () => null)).ToArray();
            if (type == typeof(byte[])) return item.Name.Contains("json", StringComparison.OrdinalIgnoreCase) || item.Name == "rgba"
                ? Lengths<byte>(4, 0, 3)
                : new (string, Func<object>)[] { (item.Name + " known", () => container.Clone()), (item.Name + " null", () => null), (item.Name + "[0]", () => Bytes(0)),
                    (item.Name + "[15]", () => Bytes(15, 7)), (item.Name + "[17]", () => Bytes(17, 7)), (item.Name + " zero", () => Bytes(16)), (item.Name + " unknown", () => Bytes(16, 7)) };
            if (type == typeof(double[])) return Lengths<double>(1, 0, 3, 12, 16, 17);
            if (type == typeof(float[])) return Lengths<float>(36, 0, 17, 18, 48);
            if (type == typeof(uint[])) return Lengths<uint>(16, 0, 3, 15, 17);
            if (type == typeof(ulong[])) return Lengths<ulong>(1, 0, 4);
            if (type == typeof(ushort[])) return Lengths<ushort>(8, 0);
            if (type == typeof(string)) return new (string, Func<object>)[] { (item.Name + " port", () => port ?? "spawn"), (item.Name + " null", () => null), (item.Name + " ''", () => ""),
                (item.Name + " with 0", () => "a\0b"), (item.Name + " guid", () => "0f0e0d0c-0b0a-0908-0706-050403020100"), (item.Name + " guid 0", () => Guid.Empty.ToString()) };
            if (typeof(IEnumerable<string>).IsAssignableFrom(type)) return new (string, Func<object>)[] { (item.Name + "[1]", () => new[] { "a" }), (item.Name + " null", () => null),
                (item.Name + "[0]", () => Array.Empty<string>()), (item.Name + "[2]", () => new[] { "a", "" }) };
            if (type == typeof(ulong)) return (item.Name == "instance" ? new[] { instance, 0ul, 999ul } : item.Name == "generation" ? new[] { generation, 0ul } : new[] { 1ul, 0ul, new LiberaFxName(port ?? "").Id })
                .Select(value => (item.Name + " " + (item.Name == "generation" ? Known(value) : value.ToString()), (Func<object>)(() => value))).ToArray();
            if (type == typeof(uint)) return (item.Name.EndsWith("Count", StringComparison.Ordinal) ? new[] { 1u, 0u } : new[] { 0u, 1u, 2u }).Select(value => (item.Name + " " + value, (Func<object>)(() => value))).ToArray();
            if (type == typeof(int)) return new[] { 1, 0, -1 }.Select(value => (item.Name + " " + value, (Func<object>)(() => value))).ToArray();
            if (type == typeof(double)) return new[] { 0.5, 0, -1, double.NaN }.Select(value => (item.Name + " " + value.ToString(CultureInfo.InvariantCulture), (Func<object>)(() => value))).ToArray();
            if (type == typeof(bool)) return new[] { false, true }.Select(value => (item.Name + " " + value, (Func<object>)(() => value))).ToArray();
            if (type == typeof(LiberaFxName)) return new[] { port ?? "", "", "nobody" }.Select(value => (item.Name + " '" + value + "'", (Func<object>)(() => new LiberaFxName(value)))).ToArray();
            if (type.IsArray)
            {
                var element = type.GetElementType();
                return new[] { 2, 0, 257 }.Select(length => (item.Name + "[" + length + "]", (Func<object>)(() => Array.CreateInstance(element, length))))
                    .Append((item.Name + " null", () => null)).ToArray();
            }
            var inner = Nullable.GetUnderlyingType(type);
            if ((inner ?? type).IsEnum)
            {
                var values = Enum.GetValues(inner ?? type).Cast<object>().Take(2).Append(Enum.ToObject(inner ?? type, 99)).Select(value => (item.Name + " " + value, (Func<object>)(() => value)));
                return (inner == null ? values : values.Prepend((item.Name + " null", () => null))).ToArray();
            }
            if (type.IsValueType) return new (string, Func<object>)[] { (item.Name + " default", () => Activator.CreateInstance(type)) };
            return new (string, Func<object>)[] { (item.Name + " null", () => null) };
        }
    }
}
#endif
