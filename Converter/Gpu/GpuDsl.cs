using System.Collections.ObjectModel;
using System.Globalization;
using System.Text;

namespace LiberaFx.Converter.Gpu;

public abstract record DslExpression(TextSpan Span);
public sealed record DslLiteral(double Value, GpuType Type, TextSpan Source) : DslExpression(Source);
public sealed record DslName(string Name, bool IsAttribute, TextSpan Source) : DslExpression(Source);
public sealed record DslUnary(string Operator, DslExpression Value, TextSpan Source) : DslExpression(Source);
public sealed record DslBinary(string Operator, DslExpression Left, DslExpression Right, TextSpan Source) : DslExpression(Source);
public sealed record DslCall(string Name, IReadOnlyList<DslExpression> Arguments, string? Parameter, TextSpan Source) : DslExpression(Source);
public sealed record DslSwizzle(DslExpression Value, string Components, TextSpan Source) : DslExpression(Source);
public abstract record DslStatement(TextSpan Span);
public sealed record DslLet(string Name, DslExpression Value, TextSpan Source) : DslStatement(Source);
public sealed record DslAssign(string Attribute, string? Components, string Operator, DslExpression Value, TextSpan Source) : DslStatement(Source);
/// <summary>#359: <c>variable "hits" = 0.0;</c> with the initial value, or <c>set "hits" = read("hits") + 1.0 when landed;</c>.</summary>
public sealed record DslVariable(string Name, bool IsSet, DslExpression Value, DslExpression? Condition, TextSpan Source) : DslStatement(Source);
public sealed record GpuDslAst(IReadOnlyList<DslStatement> Statements);
public sealed record DslLoweringOptions
{
    public IReadOnlyDictionary<TextSpan, string>? NodeIdsBySpan { get; init; }
    public IReadOnlyDictionary<TextSpan, string>? WriteIdsBySpan { get; init; }
    public IReadOnlyList<AttributeDeclaration>? AttributeDeclarations { get; init; }
}
public sealed class DslSource
{
    public string Text { get; }
    public IReadOnlyDictionary<TextSpan, string> NodeIdsBySpan { get; }
    public IReadOnlyDictionary<TextSpan, string> WriteIdsBySpan { get; }
    internal DslSource(string text, Dictionary<TextSpan, string> nodes, Dictionary<TextSpan, string> writes)
    { Text = text; NodeIdsBySpan = new ReadOnlyDictionary<TextSpan, string>(nodes); WriteIdsBySpan = new ReadOnlyDictionary<TextSpan, string>(writes); }
}

/// <summary>
/// Independent bounded expression DSL. Both textual and visual frontends lower to KernelGraph.
/// Let bindings are immutable; attribute assignments are sequential and lower to final SSA stores.
/// Emit returns ID/span maps for this limited grammar, not arbitrary text-to-visual-layout reconstruction.
/// </summary>
public static class GpuDsl
{
    public static GpuDslAst Parse(string text, GpuLimits? limits = null) => new Parser(text, limits ?? new()).Parse();
    public static KernelGraph Compile(string text, string kernelId, KernelStage stage, GpuLimits? limits = null,
        DslLoweringOptions? options = null, IReadOnlyList<ResourceDeclaration>? resources = null)
        => Lower(Parse(text, limits), kernelId, stage, limits, options, resources);
    public static KernelGraph Lower(GpuDslAst ast, string kernelId, KernelStage stage, GpuLimits? limits = null,
        DslLoweringOptions? options = null, IReadOnlyList<ResourceDeclaration>? resources = null)
        => new Lowerer(kernelId, stage, limits ?? new(), options ?? new(), resources ?? []).Run(ast);

    /// <summary>#323: a formula: one expression, nothing after it.</summary>
    internal static DslExpression ParseFormula(string text) => new Parser(text, new()).ParseFormula();
    /// <summary>The nodes of a pack operator's formula for these inputs, and the one that is its result (which may be an input as it is).
    /// Inputs that are left out get their defaults.</summary>
    internal static (IReadOnlyList<GpuNode> Nodes, GpuNode Result) LowerFormula(NodePackOperator item, IReadOnlyDictionary<string, NodePackOperator> pack,
        IReadOnlyList<GpuNode> inputs, GpuType result, Func<string> nextId) =>
        new Lowerer("", KernelStage.Update, new() { MaxNodesPerKernel = NodePackFormula.MaximumNodes }, new(), []) { formula = new(pack, nextId) }.RunFormula(item, inputs, result);

    private static GpuValidationException Error(string message, TextSpan span, string? kernel = null, string? node = null)
        => new([new("Dsl", message, kernel, node, null, span)]);
    private sealed record Token(string Text, int Start, int Length, bool String = false)
    { public TextSpan Span => new(Start, Length); }
    private sealed class Parser
    {
        private readonly List<Token> tokens = [];
        private readonly GpuLimits limits;
        private int index, depth;
        private Token Current => tokens[index];
        public Parser(string text, GpuLimits limits)
        {
            this.limits = limits;
            // Reuse the public limits guard without admitting source code to the shader.
            GpuCompiler.Validate(new GpuProgram(), limits);
            if (text is null || Encoding.UTF8.GetByteCount(text) > limits.MaxJsonBytes)
                throw Error("Text exceeds the byte limit.", new(0, 0));
            for (int i = 0; i < text.Length;)
            {
                int start = i;
                char c = text[i];
                if (char.IsWhiteSpace(c)) { i++; continue; }
                if (c == '/' && i + 1 < text.Length && text[i + 1] == '/')
                { while (i < text.Length && text[i] != '\n') i++; continue; }
                if (char.IsAsciiLetter(c) || c == '_')
                {
                    while (i < text.Length && (char.IsAsciiLetterOrDigit(text[i]) || text[i] == '_')) i++;
                    if (i - start > 128) throw Error("Identifier too long.", new(start, i - start));
                    tokens.Add(new(text[start..i], start, i - start));
                }
                else if (char.IsAsciiDigit(c) || c == '.' && i + 1 < text.Length && char.IsAsciiDigit(text[i + 1]))
                {
                    bool dot = false;
                    while (i < text.Length && (char.IsAsciiDigit(text[i]) || text[i] == '.' && !dot))
                    { if (text[i] == '.') dot = true; i++; }
                    if (i < text.Length && text[i] is 'e' or 'E')
                    {
                        i++; if (i < text.Length && text[i] is '+' or '-') i++;
                        while (i < text.Length && char.IsAsciiDigit(text[i])) i++;
                    }
                    if (i < text.Length && text[i] is 'u' or 'i' or 'f') i++;
                    tokens.Add(new(text[start..i], start, i - start));
                }
                else if (c == '"')
                {
                    i++;
                    var value = new StringBuilder();
                    while (i < text.Length && text[i] != '"')
                    {
                        var current = text[i++];
                        if (current == '\\')
                        {
                            if (i >= text.Length || text[i] is not ('\\' or '"'))
                                throw Error("Only escaped quotes and backslashes are allowed in strings.", new(start, i - start));
                            current = text[i++];
                        }
                        if (char.IsControl(current)) throw Error("Control characters are not allowed in strings.", new(start, i - start));
                        value.Append(current);
                        if (value.Length > 128) throw Error("String parameter too long.", new(start, i - start));
                    }
                    if (i >= text.Length) throw Error("Unterminated string.", new(start, i - start));
                    i++;
                    tokens.Add(new(value.ToString(), start, i - start, true));
                }
                else if ("@.=;()+-*/, ".Contains(c))
                {
                    i++;
                    if (i < text.Length && text[i] == '=' && c is '+' or '-' or '*' or '/') i++;
                    tokens.Add(new(text[start..i], start, i - start));
                }
                else throw Error($"Unexpected character '{c}'.", new(i, 1));
                if (tokens.Count > Math.Min(262144, (long)limits.MaxNodesPerKernel * 32))
                    throw Error("Token limit exceeded.", new(start, i - start));
            }
            tokens.Add(new("", text.Length, 0));
        }
        private bool Take(string text)
        { if (Current.String || Current.Text != text) return false; index++; return true; }
        private Token Require(string text)
        { var t = Current; if (!Take(text)) throw Error($"Expected '{text}'.", t.Span); return t; }
        private string Name()
        {
            var t = Current;
            if (t.String || t.Text.Length == 0 || !(char.IsAsciiLetter(t.Text[0]) || t.Text[0] == '_'))
                throw Error("Expected identifier.", t.Span);
            index++; return t.Text;
        }
        private static TextSpan Through(int start, Token end) => new(start, end.Start + end.Length - start);
        public GpuDslAst Parse()
        {
            var statements = new List<DslStatement>();
            while (Current.Text.Length > 0)
            {
                int start = Current.Start;
                if (Take("let"))
                {
                    var name = Name(); Require("="); var value = Expression();
                    statements.Add(new DslLet(name, value, Through(start, Require(";"))));
                }
                else if (Current is { String: false, Text: "variable" or "set" })
                {
                    var isSet = Take("set") || !Take("variable");
                    if (!Current.String) throw Error("The name of a variable stands in quotes: variable \"hits\" = 0.0;", Current.Span);
                    var name = Current.Text; index++; Require("="); var value = Expression();
                    var condition = isSet && Take("when") ? Expression() : null;
                    statements.Add(new DslVariable(name, isSet, value, condition, Through(start, Require(";"))));
                }
                else
                {
                    Require("@"); var attribute = Name(); string? components = null;
                    if (Take(".")) components = Name();
                    var op = Current.Text;
                    if (op is not ("=" or "+=" or "-=" or "*=" or "/=")) throw Error("Expected attribute assignment.", Current.Span);
                    index++; var value = Expression();
                    statements.Add(new DslAssign(attribute, components, op, value, Through(start, Require(";"))));
                }
                if (statements.Count > limits.MaxNodesPerKernel * 2L) throw Error("Statement limit exceeded.", Current.Span);
            }
            return new(statements.AsReadOnly());
        }
        public DslExpression ParseFormula()
        {
            if (tokens.Count == 1) throw Error("The formula is empty.", Current.Span);
            var value = Expression();
            if (index < tokens.Count - 1) throw Error($"A formula is one expression; it ends before '{Current.Text}'.", Current.Span);
            return value;
        }
        private DslExpression Expression(int minimum = 0)
        {
            if (++depth > Math.Min(64, limits.MaxJsonDepth * 2)) throw Error("Expression nesting limit exceeded.", Current.Span);
            DslExpression left;
            var first = Current;
            if (Take("-") || Take("+"))
                left = new DslUnary(first.Text, Expression(30), new(first.Start, tokens[index - 1].Start + tokens[index - 1].Length - first.Start));
            else if (Take("("))
            { left = Expression(); Require(")"); }
            else if (Take("@"))
            { left = new DslName(Name(), true, Through(first.Start, tokens[index - 1])); }
            else if (first.Text is "true" or "false")
            { index++; left = new DslLiteral(first.Text == "true" ? 1 : 0, GpuType.Bool, first.Span); }
            else if (first.Text.Length > 0 && (char.IsAsciiDigit(first.Text[0]) || first.Text[0] == '.'))
            {
                index++;
                var suffix = first.Text[^1];
                var type = suffix == 'u' ? GpuType.UInt : suffix == 'i' ? GpuType.Int : GpuType.Float;
                var number = suffix is 'u' or 'i' or 'f' ? first.Text[..^1] : first.Text;
                if (!double.TryParse(number, NumberStyles.Float, CultureInfo.InvariantCulture, out var v) || !double.IsFinite(v))
                    throw Error("Invalid numeric literal.", first.Span);
                left = new DslLiteral(v, type, first.Span);
            }
            else
            {
                var name = Name();
                if (Take("("))
                {
                    var args = new List<DslExpression>(); string? parameter = null;
                    if (name == "read")
                    {
                        if (!Current.String) throw Error("read requires the name of a variable in quotes.", Current.Span);
                        parameter = Current.Text; index++; Require(")");
                    }
                    else if (name == "param")
                    {
                        if (!Current.String) throw Error("param requires a fixed uniform-name string.", Current.Span);
                        parameter = Current.Text; index++; Require(")");
                    }
                    else if (name is "sampleFlowMap" or "sampleField" or "fieldInside" or "worldField")
                    {
                        if (!Current.String) throw Error($"{name} requires a fixed resource or field name string.", Current.Span);
                        parameter = Current.Text; index++; Require(",");
                        args.Add(Expression()); Require(")");
                    }
                    else if (name is "sceneDepth" or "collide" or "collideShape" or "pointSetSample" or "pointSetRead" or "pointSetCount" or "decompose")
                    {
                        // W7c / Point Sets: "Field:output", then the position (and for collide the velocity and settings).
                        if (!Current.String) throw Error($"{name} requires a fixed Scene Depth Field name string.", Current.Span);
                        parameter = Current.Text; index++;
                        while (Take(",")) { args.Add(Expression()); if (args.Count > (name == "collideShape" ? 5 : 3)) throw Error("Function arity limit exceeded.", Current.Span); }
                        Require(")");
                    }
                    else if (!Take(")"))
                    {
                        // spring and arrive take five arguments; matrix (#182) takes its 16 numbers, a function that grows (#359) its most.
                        var most = name == "matrix" ? 16 : GpuOperationRegistry.TryGetDslOperation(name, out var called) &&
                            GpuOperationRegistry.Operations[called] is { Grows: true } growing ? growing.MaxInputs : 5;
                        if (name == "choose" && Current.String) { parameter = Current.Text; index++; Require(","); }
                        do { args.Add(Expression()); if (args.Count > most) throw Error("Function arity limit exceeded.", Current.Span); } while (Take(","));
                        Require(")");
                    }
                    left = new DslCall(name, args.AsReadOnly(), parameter, Through(first.Start, tokens[index - 1]));
                }
                else left = new DslName(name, false, first.Span);
            }
            while (Take("."))
            {
                var components = Name();
                left = new DslSwizzle(left, components, new(left.Span.Start, tokens[index - 1].Start + tokens[index - 1].Length - left.Span.Start));
            }
            while (true)
            {
                string op = Current.Text;
                int precedence = op is "+" or "-" ? 10 : op is "*" or "/" ? 20 : -1;
                if (precedence < minimum) break;
                index++; var right = Expression(precedence + 1);
                left = new DslBinary(op, left, right, new(left.Span.Start, right.Span.Start + right.Span.Length - left.Span.Start));
            }
            depth--; return left;
        }
    }

    private sealed class Lowerer
    {
        private readonly string id;
        private readonly KernelStage stage;
        private readonly GpuLimits limits;
        private readonly DslLoweringOptions options;
        private readonly IReadOnlyDictionary<string, ResourceDeclaration> resources;
        private readonly IReadOnlyList<ResourceDeclaration> resourceDeclarations;
        private readonly IReadOnlyList<AttributeDeclaration> attributeDeclarations;
        private readonly List<GpuNode> nodes = [];
        private readonly Dictionary<string, GpuNode> locals = new(StringComparer.Ordinal);
        private readonly Dictionary<string, GpuNode> attributes = new(StringComparer.Ordinal);
        private readonly Dictionary<string, AttributeWrite> writes = new(StringComparer.Ordinal);
        private readonly Dictionary<string, GpuType> variables = new(StringComparer.Ordinal);
        private readonly HashSet<string> reservedIds;
        private int sequence, depth;
        /// <summary>#323: what the names of a formula mean; null for the text of a kernel.</summary>
        internal FormulaScope? formula { private get; init; }
        internal sealed class FormulaScope(IReadOnlyDictionary<string, NodePackOperator> pack, Func<string> nextId)
        {
            public readonly IReadOnlyDictionary<string, NodePackOperator> Pack = pack;
            public readonly Func<string> NextId = nextId;
            public readonly List<string> Calls = [];
            public Dictionary<string, GpuNode> Inputs = [];
            public int Steps;
        }
        /// <summary>A problem of the whole formula, not of the called operator it was met in.</summary>
        private static GpuValidationException FormulaError(string message, TextSpan span) => new([new("Formula", message, Span: span)]);
        public (IReadOnlyList<GpuNode> Nodes, GpuNode Result) RunFormula(NodePackOperator item, IReadOnlyList<GpuNode> inputs, GpuType result)
        {
            var defaults = GpuOperationRegistry.GetDefaultInputs(item.Descriptor, result);
            var last = InFormula(item, [.. inputs, .. defaults.Skip(inputs.Count).Select(input => Default(input, new(0, 0)))]);
            return (nodes, last);
        }
        private GpuNode Default(GpuInputDescriptor input, TextSpan span) =>
            New(new() { Op = GpuOp.Constant, Type = input.DefaultType, Value = [.. input.DefaultValue] }, span, false);
        private GpuNode InFormula(NodePackOperator item, IReadOnlyList<GpuNode> inputs)
        {
            var outer = formula!.Inputs;
            formula.Inputs = item.Descriptor.Inputs.Select((input, index) => (input.Id, Node: inputs[index])).ToDictionary(pair => pair.Id, pair => pair.Node, StringComparer.Ordinal);
            formula.Calls.Add(item.Id);
            try { return Expression(item.Formula); }
            finally { formula.Calls.RemoveAt(formula.Calls.Count - 1); formula.Inputs = outer; }
        }
        private GpuNode PackCall(DslCall c, NodePackOperator target)
        {
            var d = target.Descriptor;
            if (target.Lsl is not null) throw Error($"'{target.Id}' is made by a shader function; a formula cannot call it.", c.Span);
            if (target.Handler) throw Error($"'{target.Id}' is made by the pack's DLL; a formula cannot call it.", c.Span);
            if (formula!.Calls.Contains(target.Id))
                throw FormulaError($"'{target.Id}' calls itself: {string.Join(" → ", [.. formula.Calls.SkipWhile(name => name != target.Id), target.Id])}.", c.Span);
            if (c.Arguments.Count < d.MinInputs || c.Arguments.Count > d.MaxInputs)
                throw Error($"'{target.Id}' takes {(d.MinInputs == d.MaxInputs ? $"{d.MinInputs}" : $"{d.MinInputs} to {d.MaxInputs}")} inputs, not {c.Arguments.Count}.", c.Span, id);
            var arguments = c.Arguments.Select(Expression).ToList();
            arguments.AddRange(d.Inputs.Skip(arguments.Count).Select(input => Default(input, c.Span)));
            if (!GpuOperationRegistry.TryInferType(d, arguments.Select(argument => argument.Type).ToArray(), out var type))
                throw Error($"'{target.Id}' does not take {string.Join(", ", arguments.Select(argument => argument.Type))} ({d.Policy}).", c.Span, id);
            GpuNode result;
            try { result = InFormula(target, arguments); }
            catch (GpuValidationException error)
            {
                // The place is the call in this formula, not one inside the other operator's text.
                var problem = error.Diagnostics[0];
                throw FormulaError(problem.Code == "Formula" ? problem.Message : $"In '{target.Id}': {problem.Message}", c.Span);
            }
            return result.Type == type ? result : throw Error($"'{target.Id}' gives {result.Type}, but its \"typePolicy\" says {type}.", c.Span, id);
        }
        /// <summary>Only what its inputs decide: no setting, resource, particle or time.</summary>
        private void RequireFormulaFunction(DslCall c)
        {
            if (c.Name is "float2" or "float3" or "float4") return;
            if (GpuOperationRegistry.TryGetDslOperation(c.Name, out var op) && NodePackFormula.FollowsInputs(GpuOperationRegistry.Operations[op])) return;
            if (NodePackFormula.IsFunction(c.Name))
                throw Error($"A formula cannot use '{c.Name}': its value does not depend on its inputs alone. Add an input and wire the value to it.", c.Span, id);
            var near = GpuOperationRegistry.Operations.Values.Select(d => d.DslName).Concat(formula!.Pack.Keys)
                .FirstOrDefault(name => name.Equals(c.Name, StringComparison.OrdinalIgnoreCase));
            throw Error($"Unknown function '{c.Name}'.{(near is null ? "" : $" Did you mean '{near}'?")}", c.Span with { Length = c.Name.Length }, id);
        }
        public Lowerer(string id, KernelStage stage, GpuLimits limits, DslLoweringOptions options,
            IReadOnlyList<ResourceDeclaration> resources)
        {
            this.id = id; this.stage = stage; this.limits = limits; this.options = options;
            resourceDeclarations = resources.ToArray();
            attributeDeclarations = options.AttributeDeclarations ?? ParticleAbi.Attributes;
            if (attributeDeclarations.Count > limits.MaxAttributes) throw Error("Attribute limit exceeded.", new(0, 0), id);
            this.resources = resources.Where(resource => resource is not null && resource.Id is not null)
                .GroupBy(resource => resource.Id, StringComparer.Ordinal)
                .ToDictionary(group => group.Key, group => group.First(), StringComparer.Ordinal);
            if (options.NodeIdsBySpan?.Count > limits.MaxNodesPerKernel || options.WriteIdsBySpan?.Count > limits.MaxAttributes)
                throw Error("ID mapping limits exceeded.", new(0, 0), id);
            reservedIds = options.NodeIdsBySpan?.Values.ToHashSet(StringComparer.Ordinal) ?? [];
        }
        private GpuNode New(GpuNode node, TextSpan span, bool reuseId = true)
        {
            if (formula is not null && nodes.Count >= limits.MaxNodesPerKernel)
                throw FormulaError($"The formula grows to more than {limits.MaxNodesPerKernel} nodes, with the operators it calls.", span);
            if (nodes.Count >= limits.MaxNodesPerKernel) throw Error("Lowered node limit exceeded.", span, id);
            string nodeId;
            if (formula is not null) nodeId = formula.NextId();
            else if (reuseId && options.NodeIdsBySpan is not null && options.NodeIdsBySpan.TryGetValue(span, out var mapped))
            {
                nodeId = mapped;
                if (nodes.Any(n => n.Id == nodeId)) throw Error("Duplicate mapped expression ID.", span, id, nodeId);
            }
            else
            {
                do { nodeId = $"text_{sequence++:D6}"; } while (reservedIds.Contains(nodeId) || nodes.Any(n => n.Id == nodeId));
            }
            node = node with { Id = nodeId, SourceSpan = span }; nodes.Add(node); return node;
        }
        private GpuNode ReadAttribute(string name, TextSpan span)
        {
            if (!ValidLocal(name)) throw Error("Invalid attribute identifier.", span, id);
            if (formula is not null) throw Error($"A formula does not read particle attributes: add an input and wire {name} to it.", span, id);
            if (attributes.TryGetValue(name, out var n) &&
                !(n.Op == GpuOp.ReadAttribute && !writes.ContainsKey(name) &&
                  options.NodeIdsBySpan is not null && options.NodeIdsBySpan.ContainsKey(span)))
                return n;
            var attr = attributeDeclarations.FirstOrDefault(a => a.Id == name) ?? throw Error($"Unknown attribute '{name}'.", span, id);
            n = New(new() { Op = GpuOp.ReadAttribute, Type = attr.Type, Attribute = name }, span); attributes[name] = n; return n;
        }
        private GpuNode Binary(string op, GpuNode a, GpuNode b, TextSpan span)
        {
            var type = a.Type == b.Type ? a.Type : a.Type == GpuType.Float && GpuOperationRegistry.Float(b.Type) ? b.Type :
                b.Type == GpuType.Float && GpuOperationRegistry.Float(a.Type) ? a.Type : throw Error("Only matching types or float scalar broadcast are supported.", span, id);
            return New(new()
            {
                Op = op switch { "+" => GpuOp.Add, "-" => GpuOp.Sub, "*" => GpuOp.Mul, "/" => GpuOp.Div, _ => throw Error("Unknown binary operator.", span, id) },
                Type = type,
                Inputs = [a.Id, b.Id]
            }, span);
        }
        private int[] Components(string text, GpuType type, TextSpan span, bool writing = false)
        {
            if (string.IsNullOrEmpty(text) || text.Length > 4 || GpuOperationRegistry.Components(type) < 2 || !GpuOperationRegistry.Float(type))
                throw Error("Swizzle requires a float vector and 1–4 components.", span, id);
            var indices = text.Select(c => c switch { 'x' or 'r' => 0, 'y' or 'g' => 1, 'z' or 'b' => 2, 'w' or 'a' => 3, _ => -1 }).ToArray();
            if (indices.Any(i => i < 0 || i >= GpuOperationRegistry.Components(type)) || writing && indices.Distinct().Count() != indices.Length)
                throw Error("Invalid or duplicate write component.", span, id);
            return indices;
        }
        private GpuNode Component(GpuNode n, int index, TextSpan span, bool reuseId = false) => New(new() { Op = GpuOp.Component, Type = GpuType.Float, Inputs = [n.Id], ComponentIndex = index }, span, reuseId);
        private GpuNode Swizzle(GpuNode n, string text, TextSpan span)
        {
            var indices = Components(text, n.Type, span);
            if (indices.Length == 1) return Component(n, indices[0], span, true);
            var values = indices.Select(i => Component(n, i, span)).ToArray();
            return New(new() { Op = GpuOp.Compose, Type = VectorType(indices.Length), Inputs = values.Select(v => v.Id).ToList() }, span);
        }
        private static GpuType VectorType(int count) => count switch { 1 => GpuType.Float, 2 => GpuType.Float2, 3 => GpuType.Float3, 4 => GpuType.Float4, _ => throw new InvalidOperationException() };
        private GpuNode Expression(DslExpression e)
        {
            if (e?.Span is null) throw Error("Null AST expression/span.", new(0, 0), id);
            if (formula is not null && ++formula.Steps > NodePackFormula.MaximumSteps)
                throw FormulaError($"The formula takes more than {NodePackFormula.MaximumSteps} steps, with the operators it calls.", e.Span);
            if (++depth > 64) throw Error("AST expression depth exceeded.", e.Span, id);
            GpuNode result = e switch
            {
                DslLiteral l => New(new() { Op = GpuOp.Constant, Type = l.Type, Value = [l.Value] }, e.Span),
                DslName { IsAttribute: true } n => ReadAttribute(n.Name, e.Span),
                DslName n => Name(n),
                DslBinary b => Binary(b.Operator, Expression(b.Left), Expression(b.Right), e.Span),
                DslUnary u => Unary(u),
                DslCall c => Call(c),
                DslSwizzle s => Swizzle(Expression(s.Value), s.Components, e.Span),
                _ => throw Error("Unsupported AST expression.", e.Span, id)
            };
            depth--; return result;
        }
        private GpuNode Name(DslName n)
        {
            if (!ValidLocal(n.Name)) throw Error("Invalid local/uniform identifier.", n.Span, id);
            if (formula is not null)
                return formula.Inputs.TryGetValue(n.Name, out var input) ? input
                    : throw Error($"'{n.Name}' is not an input of this operator.{(n.Name == "dt" || ParticleAbi.Uniforms.ContainsKey(n.Name) ? $" To use the effect's {n.Name}, add an input and wire it to that." : "")}", n.Span, id);
            if (locals.TryGetValue(n.Name, out var local)) return local;
            string uniform = n.Name == "dt" ? "deltaTime" : n.Name;
            if (!ParticleAbi.Uniforms.TryGetValue(uniform, out var type)) throw Error($"Undefined local/uniform '{n.Name}'.", n.Span, id);
            return New(new() { Op = GpuOp.ReadUniform, Type = type, Uniform = uniform }, n.Span);
        }
        private GpuNode Unary(DslUnary u)
        {
            int start = nodes.Count;
            var n = Expression(u.Value);
            if (u.Operator == "+") return n;
            if (u.Operator != "-" || n.Type is GpuType.Bool or GpuType.UInt) throw Error("Unsupported unary operator/type.", u.Span, id);
            if (n.Op == GpuOp.Constant && nodes.IndexOf(n) >= start)
            {
                // Preserve signed minimum integer literals without first admitting an out-of-range positive value.
                nodes.Remove(n);
                return New(new() { Op = GpuOp.Constant, Type = n.Type, Value = n.Value.Select(v => -v).ToList() }, u.Span);
            }
            var zero = New(new() { Op = GpuOp.Constant, Type = n.Type == GpuType.Int ? GpuType.Int : GpuType.Float, Value = [0] }, u.Span, false);
            return Binary("-", zero, n, u.Span);
        }
        private GpuNode Call(DslCall c)
        {
            if (c.Arguments is null) throw Error("Null function arguments.", c.Span, id);
            if (formula is not null)
            {
                if (formula.Pack.TryGetValue(c.Name, out var target)) return PackCall(c, target);
                RequireFormulaFunction(c);
            }
            if (c.Name == "param")
            {
                if (c.Arguments.Count != 0 || c.Parameter is null || !ParticleAbi.Uniforms.TryGetValue(c.Parameter, out var t))
                    throw Error("Unknown fixed uniform parameter.", c.Span, id);
                return New(new() { Op = GpuOp.ReadUniform, Type = t, Uniform = c.Parameter }, c.Span);
            }
            if (c.Name == "read" && formula is null)
                return variables.TryGetValue(c.Parameter ?? "", out var kept) ? New(new() { Op = GpuOp.ReadVariable, Type = kept, Attribute = c.Parameter }, c.Span)
                    : throw Error($"There is no variable '{c.Parameter}' in this kernel. Add: variable \"{c.Parameter}\" = 0.0;", c.Span, id);
            if (c.Name == "sampleFlowMap")
            {
                if (c.Arguments.Count != 1 || c.Parameter is null ||
                    !resources.TryGetValue(c.Parameter, out var resource) || resource.Kind != ResourceKind.FlowMap2D)
                    throw Error("sampleFlowMap requires one coordinate input and a declared FlowMap2D resource.", c.Span, id);
                var coordinate = Expression(c.Arguments[0]);
                if (coordinate.Type is not (GpuType.Float2 or GpuType.Float3))
                    throw Error("sampleFlowMap coordinates must be Float2 UVs or Float3 world positions.", c.Span, id, coordinate.Id);
                return New(new() { Op = GpuOp.SampleFlowMap, Type = coordinate.Type, Inputs = [coordinate.Id], Resource = c.Parameter }, c.Span);
            }
            if (c.Name is "sampleField" or "fieldInside")
            {
                if (c.Arguments.Count != 1 || c.Parameter is null ||
                    !resources.TryGetValue(c.Parameter, out var slot) || slot.Field is not { } field)
                    throw Error($"{c.Name} requires one position input and a declared field.", c.Span, id);
                var position = Expression(c.Arguments[0]);
                if (position.Type != GpuType.Float3)
                    throw Error($"{c.Name} positions must be Float3 simulation-space positions.", c.Span, id, position.Id);
                return c.Name == "sampleField"
                    ? New(new() { Op = GpuOp.SampleField, Type = GpuFieldSlots.ValueType(field), Inputs = [position.Id], Resource = c.Parameter }, c.Span)
                    : New(new() { Op = GpuOp.FieldInside, Type = GpuType.Bool, Inputs = [position.Id], Resource = c.Parameter }, c.Span);
            }
            if (c.Name == "worldField")
            {
                // W6-1: worldField("Field:output", position) reads a Field of the effect's Field Graph.
                if (c.Arguments.Count != 1 || c.Parameter is null || !GpuWorldFields.TryParse(c.Parameter, out var fieldName, out var selector))
                    throw Error("worldField needs \"Field:output\" (influence, inside, distance, count, direction, nearest, force, along, tangent, captured, sinceCaptured, captureOrder, velocity, density, temperature, color or channels) and one position.", c.Span, id);
                var position = Expression(c.Arguments[0]);
                if (position.Type != GpuType.Float3)
                    throw Error("worldField positions must be Float3 simulation-space positions.", c.Span, id, position.Id);
                return New(new() { Op = GpuOp.WorldField, Type = GpuWorldFields.Type(selector), Inputs = [position.Id], Resource = fieldName, ComponentIndex = selector }, c.Span);
            }
            if (c.Name is "pointSetSample" or "pointSetCount")
            {
                // pointSetSample("Set:surface[:stream]", index) / pointSetCount("Set:points|triangles").
                var parts = c.Parameter?.Split(':') ?? [];
                var set = parts.Length > 0 ? parts[0].Trim() : "";
                if (c.Name == "pointSetCount")
                {
                    var domain = parts.Length == 2 ? parts[1].Trim() switch { "points" => 0, "triangles" => 1, _ => -1 } : -1;
                    if (c.Arguments.Count != 0 || set.Length == 0 || domain < 0)
                        throw Error("pointSetCount needs \"Set:points\" or \"Set:triangles\" and no inputs.", c.Span, id);
                    return New(new() { Op = GpuOp.PointSetCount, Type = GpuType.Float, Resource = set, ComponentIndex = domain }, c.Span);
                }
                var pick = parts.Length is 2 or 3 ? GpuPointSets.Domains.ToList().IndexOf(parts[1].Trim()) : -1;
                var stream = 0d;
                // The third part: a random stream (vertex, surface) or a sweep's duration in seconds.
                if (c.Arguments.Count is not (1 or 2) || c.Arguments.Count == 2 && !GpuPointSets.IsCurvePick(pick) || set.Length == 0 || pick < 0 || parts.Length == 3 && pick is 2 or 4 ||
                    pick == 3 && parts.Length != 3 ||
                    parts.Length == 3 && !double.TryParse(parts[2], pick == 3 ? System.Globalization.NumberStyles.Float : System.Globalization.NumberStyles.Integer,
                        System.Globalization.CultureInfo.InvariantCulture, out stream))
                    throw Error("pointSetSample needs \"Set:surface\" or \"Set:vertex\" (optionally \":stream\"), \"Set:curve\", \"Set:sweep:seconds\" or \"Set:uniform\", and one index (-1 for random; the global u for curve). The last three take the curve's number as a second input.", c.Span, id);
                var index = Expression(c.Arguments[0]);
                if (index.Type != GpuType.Float) throw Error("pointSetSample index must be Float.", c.Span, id, index.Id);
                var number = c.Arguments.Count == 2 ? Expression(c.Arguments[1]) : null;
                if (number is not null && number.Type != GpuType.Float) throw Error("pointSetSample curve must be Float.", c.Span, id, number.Id);
                return New(new() { Op = GpuOp.PointSetSample, Type = GpuType.Float4, Inputs = number is null ? [index.Id] : [index.Id, number.Id], Resource = set, ComponentIndex = pick,
                    Value = parts.Length == 3 ? [stream] : [] }, c.Span);
            }
            if (c.Name == "pointSetRead")
            {
                // pointSetRead("Normal", location), or a user attribute (#107): pointSetRead("Name:Float3", location).
                var userParts = (c.Parameter ?? "").Split(':');
                if (userParts.Length == 2 && c.Arguments.Count == 1)
                {
                    var typeIndex = GpuPointSets.UserTypeNames.ToList().IndexOf(userParts[1].Trim());
                    var name = userParts[0].Trim();
                    if (typeIndex < 0 || name.Length == 0 || GpuPointSets.Attributes.Contains(name))
                        throw Error("pointSetRead of a user attribute needs \"Name:Float\", \"Name:Float2\", \"Name:Float3\" or \"Name:Float4\".", c.Span, id);
                    var userLocation = Expression(c.Arguments[0]);
                    if (userLocation.Type != GpuType.Float4) throw Error("pointSetRead needs a Float4 Location.", c.Span, id, userLocation.Id);
                    return New(new() { Op = GpuOp.PointSetRead, Type = GpuPointSets.UserType(typeIndex + 1), Inputs = [userLocation.Id], Resource = name }, c.Span);
                }
                var attribute = GpuPointSets.Attributes.ToList().IndexOf(c.Parameter ?? "");
                if (c.Arguments.Count != 1 || attribute < 0)
                    throw Error("pointSetRead needs \"Position\", \"Normal\", \"Tangent\", \"UV0\", \"UV1\", \"Color\", \"Binormal\" or \"Scale\" and one Location.", c.Span, id);
                var location = Expression(c.Arguments[0]);
                if (location.Type != GpuType.Float4) throw Error("pointSetRead needs a Float4 Location.", c.Span, id, location.Id);
                return New(new() { Op = GpuOp.PointSetRead, Type = GpuPointSets.AttributeType(attribute), Inputs = [location.Id], ComponentIndex = attribute }, c.Span);
            }
            if (c.Name is "sceneDepth" or "collide")
            {
                // W7c: sceneDepth("Field:output", position) / collide("Field:output", position, velocity, settings).
                var sceneOp = c.Name == "sceneDepth" ? GpuOp.SceneDepth : GpuOp.SceneCollide;
                var arity = sceneOp == GpuOp.SceneDepth ? 1 : 3;
                double? depthRadius = null;
                var depthText = sceneOp == GpuOp.SceneCollide ? GpuCollideRadius.TakeSuffix(c.Parameter ?? "", out depthRadius) : c.Parameter ?? "";
                if (c.Arguments.Count != arity || c.Parameter is null || !GpuSceneDepth.TryParse(sceneOp, depthText, out var depthField, out var depthSelector))
                    throw Error(sceneOp == GpuOp.SceneDepth
                        ? "sceneDepth needs \"Field:output\" (inside, distance, direction or nearest) and one position."
                        : "collide needs \"Field:output[:size factor]\" (position, velocity or hit), a position, a velocity and (radius, bounce, friction).", c.Span, id);
                var arguments = c.Arguments.Select(Expression).ToArray();
                if (arguments.Any(argument => argument.Type != GpuType.Float3))
                    throw Error($"{c.Name} inputs must be Float3.", c.Span, id, arguments[0].Id);
                return New(new() { Op = sceneOp, Type = GpuSceneDepth.Type(sceneOp, depthSelector), Inputs = arguments.Select(argument => argument.Id).ToList(),
                    Resource = depthField, ComponentIndex = depthSelector, RadiusFromSize = depthRadius }, c.Span);
            }
            if (c.Name == "collideShape")
            {
                // #167: collideShape("shape[ inside]:output[:size factor]", position, velocity, settings, center, size).
                var shapeText = GpuCollideRadius.TakeSuffix(c.Parameter ?? "", out var shapeRadius);
                if (c.Arguments.Count != 5 || c.Parameter is null || !GpuCollideLowering.TryParse(shapeText, out var shape, out var inside, out var shapeSelector))
                    throw Error("collideShape needs \"plane|sphere|box[ inside]:position|velocity|hit[:size factor]\", a position, a velocity, (radius, bounce, friction), a center and a size.", c.Span, id);
                var shapeArguments = c.Arguments.Select(Expression).ToArray();
                if (shapeArguments.Any(argument => argument.Type != GpuType.Float3))
                    throw Error("collideShape inputs must be Float3.", c.Span, id, shapeArguments[0].Id);
                return New(new() { Op = GpuOp.CollideShape, Type = GpuCollideLowering.Type(shapeSelector), Inputs = shapeArguments.Select(argument => argument.Id).ToList(),
                    Value = [shape, inside ? 1 : 0], ComponentIndex = shapeSelector, RadiusFromSize = shapeRadius }, c.Span);
            }
            if (c.Name == "decompose")
            {
                // #182: decompose("position|rotation|quaternion|scale|valid", matrix), as the CPU Decompose Transform.
                var output = GpuOperationRegistry.DecomposeOutputs.ToList().IndexOf(c.Parameter ?? "");
                if (c.Arguments.Count != 1 || output < 0)
                    throw Error("decompose needs \"position\", \"rotation\", \"quaternion\", \"scale\" or \"valid\" and one Matrix (emitterMatrix, emitterDeltaMatrix or discontinuityDeltaMatrix).", c.Span, id);
                var matrix = Expression(c.Arguments[0]);
                if (matrix.Type != GpuType.Matrix) throw Error("decompose reads a Matrix.", c.Span, id, matrix.Id);
                return New(new() { Op = GpuOp.DecomposeTransform, Type = GpuOperationRegistry.DecomposeType(output), Inputs = [matrix.Id], ComponentIndex = output }, c.Span);
            }
            if (c.Name == "matrix")
            {
                // #182: matrix(16 number literals), row-major; the value of an unconnected Matrix input.
                var entries = c.Arguments.Select(a => a is DslLiteral { Type: GpuType.Float } literal ? literal.Value :
                    a is DslUnary { Operator: "+" or "-", Value: DslLiteral { Type: GpuType.Float } l } unary ? (unary.Operator == "-" ? -l.Value : l.Value) :
                    double.NaN).ToList();
                if (c.Parameter is not null || entries.Count != 16 || entries.Any(v => !double.IsFinite(v)))
                    throw Error("matrix needs 16 number literals, row by row.", c.Span, id);
                return New(new() { Op = GpuOp.Constant, Type = GpuType.Matrix, Value = entries }, c.Span);
            }
            if (c.Name == "scalability")
            {
                // #109: scalability(low, medium, high, ultra, cinematic) with five number literals; follows the live tier.
                var tierValues = c.Arguments.Select(a => a is DslLiteral { Type: GpuType.Float } literal ? literal.Value :
                    a is DslUnary { Operator: "+" or "-", Value: DslLiteral { Type: GpuType.Float } l } unary ? (unary.Operator == "-" ? -l.Value : l.Value) :
                    double.NaN).ToList();
                if (c.Parameter is not null || tierValues.Count != GpuScalabilityLowering.TierCount || tierValues.Any(v => !double.IsFinite(v)))
                    throw Error("scalability needs five number literals: Low, Medium, High, Ultra, Cinematic.", c.Span, id);
                return New(new() { Op = GpuOp.Scalability, Type = GpuType.Float, Value = tierValues }, c.Span);
            }
            var wraps = c is { Name: "choose", Parameter: "wrap" }; // #359: choose("wrap", index, a, b, ...)
            if (c.Parameter is not null && !wraps) throw Error("Unexpected function parameter payload.", c.Span, id);
            GpuOp op;
            if (c.Name is "float2" or "float3" or "float4") op = GpuOp.Compose;
            else if (!GpuOperationRegistry.TryGetDslOperation(c.Name, out op))
                throw Error($"Unknown safe function '{c.Name}'.", c.Span, id);
            var descriptor = GpuOperationRegistry.Operations[op];
            bool noise = descriptor.Policy is TypePolicy.GradientNoise or TypePolicy.FractalNoise;
            if (c.Arguments.Count < (noise ? 1 : descriptor.MinInputs) || c.Arguments.Count > descriptor.MaxInputs)
                throw Error($"'{c.Name}' does not take {c.Arguments.Count} inputs. {InputsOf(descriptor)}", c.Span, id);
            var constructorType = c.Name == "float2" ? GpuType.Float2 : c.Name == "float3" ? GpuType.Float3 : GpuType.Float4;
            if (op == GpuOp.Compose && c.Arguments.Count == GpuOperationRegistry.Components(constructorType) &&
                c.Arguments.All(a => a is DslLiteral { Type: GpuType.Float } or DslUnary { Operator: "+" or "-", Value: DslLiteral { Type: GpuType.Float } }))
            {
                var values = c.Arguments.Select(a => a is DslLiteral literal ? literal.Value :
                    a is DslUnary { Value: DslLiteral l } unary ? (unary.Operator == "-" ? -l.Value : l.Value) : throw new InvalidOperationException()).ToList();
                return New(new() { Op = GpuOp.Constant, Type = constructorType, Value = values }, c.Span);
            }
            var args = c.Arguments.Select(Expression).ToList();
            if (noise)
                while (args.Count < descriptor.MaxInputs)
                {
                    var input = descriptor.Inputs[args.Count];
                    args.Add(New(new() { Op = GpuOp.Constant, Type = input.DefaultType, Value = input.DefaultValue.ToList() }, c.Span, false));
                }
            if (!GpuOperationRegistry.TryInferType(op, args.Select(a => a.Type).ToArray(), out var type))
                throw Error($"'{c.Name}' does not take ({string.Join(", ", args.Select(a => a.Type))}). {InputsOf(descriptor)}", c.Span, id);
            if (op == GpuOp.Compose && c.Name != "compose" && type != constructorType)
                throw Error("Vector constructor component count mismatch.", c.Span, id);
            return New(new() { Op = op, Type = type, Inputs = args.Select(a => a.Id).ToList(), ComponentIndex = wraps ? 1 : null }, c.Span);
        }
        // The inputs of a function, with their types where only those fit; the others take several types (Float, Float3...).
        private static string InputsOf(GpuOperationDescriptor descriptor)
        {
            var typed = descriptor.Policy is TypePolicy.GradientNoise or TypePolicy.FractalNoise or TypePolicy.Random;
            var text = "Its inputs: " + string.Join(", ", descriptor.Inputs.Select(input => typed ? $"{input.Id} {input.DefaultType}" : input.Id)) + ".";
            return typed ? text + " A whole number is written 2i (Int) or 7u (UInt)." : text;
        }
        public KernelGraph Run(GpuDslAst ast)
        {
            GpuCompiler.Validate(new GpuProgram(), limits);
            if (ast?.Statements is null || ast.Statements.Count > limits.MaxNodesPerKernel * 2L)
                throw Error("Null AST or statement limit exceeded.", new(0, 0), id);
            // Variables first: a Read takes its type from the declaration, wherever that stands.
            foreach (var declaration in ast.Statements.OfType<DslVariable>().Where(statement => !statement.IsSet))
            {
                var first = nodes.Count;
                var value = Expression(declaration.Value);
                if (value.Op != GpuOp.Constant || !GpuVariables.IsType(value.Type))
                    throw Error("The initial value of a variable is a number, float2(..) to float4(..), true or false.", declaration.Span, id);
                nodes.RemoveRange(first, nodes.Count - first);
                variables.TryAdd(declaration.Name, value.Type);
                New(new() { Op = GpuOp.Variable, Type = value.Type, Attribute = declaration.Name, Value = value.Value }, declaration.Span);
            }
            foreach (var statement in ast.Statements)
            {
                if (statement?.Span is null) throw Error("Null AST statement/span.", new(0, 0), id);
                if (statement is DslVariable { IsSet: true } set)
                {
                    var condition = set.Condition is null ? null : Expression(set.Condition);
                    var value = Expression(set.Value);
                    New(new() { Op = GpuOp.SetVariable, Type = value.Type, Attribute = set.Name, Inputs = [condition?.Id ?? "", value.Id] }, set.Span);
                    continue;
                }
                if (statement is DslVariable) continue;
                if (statement is DslLet l)
                {
                    if (!ValidLocal(l.Name) || l.Name is "dt" or "true" or "false" or "let" ||
                        ParticleAbi.Uniforms.ContainsKey(l.Name) || !locals.TryAdd(l.Name, Expression(l.Value)))
                        throw Error("Local is duplicate or reserved.", l.Span, id);
                }
                else if (statement is DslAssign a)
                {
                    var abi = attributeDeclarations.FirstOrDefault(x => x.Id == a.Attribute) ?? throw Error("Unknown write attribute.", a.Span, id);
                    var value = Expression(a.Value);
                    if (a.Components is not null)
                    {
                        var original = ReadAttribute(a.Attribute, a.Span);
                        var indices = Components(a.Components, abi.Type, a.Span, true);
                        if (a.Operator != "=") value = Binary(a.Operator[..1], Swizzle(original, a.Components, a.Span), value, a.Span);
                        if (value.Type != VectorType(indices.Length)) throw Error("Component write type mismatch.", a.Span, id);
                        var components = new List<string>();
                        for (int i = 0; i < GpuOperationRegistry.Components(abi.Type); i++)
                        {
                            int replacement = Array.IndexOf(indices, i);
                            components.Add(replacement < 0 ? Component(original, i, a.Span).Id : indices.Length == 1 ? value.Id : Component(value, replacement, a.Span).Id);
                        }
                        value = New(new() { Op = GpuOp.Compose, Type = abi.Type, Inputs = components }, a.Span);
                    }
                    else if (a.Operator != "=") value = Binary(a.Operator[..1], ReadAttribute(a.Attribute, a.Span), value, a.Span);
                    if (value.Type != abi.Type) throw Error("Attribute write requires an exact type.", a.Span, id, value.Id);
                    attributes[a.Attribute] = value;
                    var writeId = options.WriteIdsBySpan is not null && options.WriteIdsBySpan.TryGetValue(a.Span, out var mapped) ? mapped : $"write_{a.Attribute}";
                    writes[a.Attribute] = new(writeId, a.Attribute, value.Id, a.Span);
                }
                else throw Error("Unsupported AST statement.", statement?.Span ?? new(0, 0), id);
            }
            var k = new KernelGraph { Id = id, Stage = stage, Nodes = nodes, Writes = writes.Values.OrderBy(w => w.Attribute, StringComparer.Ordinal).ToList() };
            var fieldDeclarations = resourceDeclarations.Where(resource => resource.Field is not null).Select(resource => resource.Field!).ToList();
            var p = new GpuProgram { Id = "__dsl_program", Resources = resourceDeclarations.Where(resource => resource.Field is null).ToList(),
                Fields = fieldDeclarations.Count > 0 ? fieldDeclarations : null, Attributes = attributeDeclarations.ToList(),
                Kernels = [k], Flow = [new() { Id = "__dsl_flow", Kind = stage == KernelStage.Spawn ? FlowKind.Spawn : FlowKind.Update, Kernel = id }] };
            var diagnostics = GpuCompiler.Validate(p, limits);
            if (diagnostics.Count != 0) throw new GpuValidationException(diagnostics);
            return k;
        }
        private static bool ValidLocal(string? name) => !string.IsNullOrEmpty(name) && name.Length <= 128 &&
            (char.IsAsciiLetter(name[0]) || name[0] == '_') && name.All(c => char.IsAsciiLetterOrDigit(c) || c == '_');
    }

    public static DslSource Emit(KernelGraph kernel, GpuLimits? limits = null, IReadOnlyList<ResourceDeclaration>? resources = null)
    {
        resources ??= [];
        if (kernel.Nodes.FirstOrDefault(node => GpuOperatorNames.IsFromPack(node.Op)) is { } own)
            throw new GpuValidationException([new("NoText", $"'{GpuOperatorNames.FullName(own.Op)}' is an operator of a node pack; the kernel text has no word for it.", kernel.Id, own.Id)]);
        kernel = GpuCompiler.MaterializeUnconnectedDefaults(kernel);
        var fields = resources.Where(resource => resource.Field is not null).Select(resource => resource.Field!).ToList();
        var p = new GpuProgram { Id = "__dsl_program", Resources = resources.Where(resource => resource.Field is null).ToList(),
            Fields = fields.Count > 0 ? fields : null,
            Kernels = [kernel], Flow = [new() { Id = "__dsl_flow", Kind = kernel.Stage == KernelStage.Spawn ? FlowKind.Spawn : FlowKind.Update, Kernel = kernel.Id }] };
        var errors = GpuCompiler.Validate(p, limits);
        if (errors.Count > 0) throw new GpuValidationException(errors);
        var order = GpuCompiler.Topological(kernel.Nodes.ToDictionary(n => n.Id, StringComparer.Ordinal));
        var names = order.Where(n => !GpuVariables.HasNoOutput(n.Op)).Select((n, i) => (n.Id, Name: $"r{i:D4}")).ToDictionary(x => x.Id, x => x.Name, StringComparer.Ordinal);
        var text = new StringBuilder();
        var nodeMap = new Dictionary<TextSpan, string>();
        var writeMap = new Dictionary<TextSpan, string>();
        void Statement(GpuNode n, string statement)
        {
            nodeMap.Add(new(text.Length, statement.Length), n.Id);
            text.Append(statement).Append('\n');
        }
        foreach (var n in order.Where(n => n.Op == GpuOp.Variable))
            Statement(n, $"variable \"{EscapeString(n.Attribute!)}\" = {DslLiteralText(n)};");
        foreach (var n in order.Where(n => !GpuVariables.HasNoOutput(n.Op)))
        {
            string[] args = n.Inputs.Select(i => names[i]).ToArray();
            string expression = n.Op switch
            {
                GpuOp.Constant => DslLiteralText(n),
                GpuOp.ReadAttribute => $"@{n.Attribute}",
                GpuOp.ReadVariable => $"read(\"{EscapeString(n.Attribute!)}\")",
                GpuOp.ReadUniform => $"param(\"{n.Uniform}\")",
                GpuOp.SampleFlowMap => $"sampleFlowMap(\"{EscapeString(n.Resource!)}\", {args[0]})",
                GpuOp.SampleField => $"sampleField(\"{EscapeString(n.Resource!)}\", {args[0]})",
                GpuOp.FieldInside => $"fieldInside(\"{EscapeString(n.Resource!)}\", {args[0]})",
                GpuOp.WorldField => $"worldField(\"{EscapeString(GpuWorldFields.Format(n.Resource!, n.ComponentIndex!.Value))}\", {args[0]})",
                GpuOp.SceneDepth or GpuOp.SceneCollide => $"{GpuOperationRegistry.Operations[n.Op].DslName}(\"{EscapeString(GpuSceneDepth.Format(n.Op, n.Resource!, n.ComponentIndex!.Value) + GpuCollideRadius.Suffix(n.RadiusFromSize))}\", {string.Join(", ", args)})",
                GpuOp.PointSetSample => $"pointSetSample(\"{EscapeString(n.Resource!)}:{GpuPointSets.Domains[n.ComponentIndex!.Value]}{(n.Value.Count == 1 ? ":" + n.Value[0].ToString(System.Globalization.CultureInfo.InvariantCulture) : "")}\", {string.Join(", ", args)})",
                GpuOp.PointSetRead when n.Resource is not null => $"pointSetRead(\"{EscapeString(n.Resource)}:{GpuPointSets.UserTypeNames[GpuPointSets.UserWidth(n.Type) - 1]}\", {args[0]})",
                GpuOp.PointSetRead => $"pointSetRead(\"{GpuPointSets.Attributes[n.ComponentIndex!.Value]}\", {args[0]})",
                GpuOp.PointSetCount => $"pointSetCount(\"{EscapeString(n.Resource!)}:{(n.ComponentIndex == 0 ? "points" : "triangles")}\")",
                GpuOp.CollideShape => $"collideShape(\"{GpuCollideLowering.Format((int)n.Value[0], n.Value[1] == 1, n.ComponentIndex!.Value)}{GpuCollideRadius.Suffix(n.RadiusFromSize)}\", {string.Join(", ", args)})",
                GpuOp.DecomposeTransform => $"decompose(\"{GpuOperationRegistry.DecomposeOutputs[n.ComponentIndex!.Value]}\", {args[0]})",
                GpuOp.Scalability => $"scalability({string.Join(", ", n.Value.Select(v => ((float)v).ToString("R", CultureInfo.InvariantCulture)))})",
                GpuOp.Choose when n.ComponentIndex == 1 => $"choose(\"wrap\", {string.Join(", ", args)})",
                GpuOp.Add => $"{args[0]} + {args[1]}",
                GpuOp.Sub => $"{args[0]} - {args[1]}",
                GpuOp.Mul => $"{args[0]} * {args[1]}",
                GpuOp.Div => $"{args[0]} / {args[1]}",
                GpuOp.Component => $"{args[0]}.{"xyzw"[n.ComponentIndex!.Value]}",
                _ => $"{(n.Op == GpuOp.Compose ? DslTypeName(n.Type) : GpuOperationRegistry.Operations[n.Op].DslName)}({string.Join(", ", args)})"
            };
            text.Append("let ").Append(names[n.Id]).Append(" = ");
            nodeMap.Add(new(text.Length, expression.Length), n.Id);
            text.Append(expression).Append(";\n");
        }
        foreach (var n in order.Where(n => n.Op == GpuOp.SetVariable))
            Statement(n, $"set \"{EscapeString(n.Attribute!)}\" = {names[n.Inputs[1]]} when {names[n.Inputs[0]]};");
        foreach (var w in kernel.Writes.OrderBy(w => w.Attribute, StringComparer.Ordinal))
        {
            int start = text.Length;
            text.Append('@').Append(w.Attribute).Append(" = ").Append(names[w.Value]).Append(';');
            writeMap.Add(new(start, text.Length - start), w.Id); text.Append('\n');
        }
        return new(text.ToString(), nodeMap, writeMap);
    }
    private static string DslLiteralText(GpuNode n)
    {
        string Literal(double value) => n.Type switch
        {
            GpuType.Bool => value == 0 ? "false" : "true",
            GpuType.Int => value.ToString("0", CultureInfo.InvariantCulture) + "i",
            GpuType.UInt => value.ToString("0", CultureInfo.InvariantCulture) + "u",
            _ => ((float)value).ToString("R", CultureInfo.InvariantCulture)
        };
        return n.Value.Count == 1 ? Literal(n.Value[0]) : $"{DslTypeName(n.Type)}({string.Join(", ", n.Value.Select(Literal))})";
    }
    private static string EscapeString(string value) => value.Replace("\\", "\\\\", StringComparison.Ordinal)
        .Replace("\"", "\\\"", StringComparison.Ordinal);
    private static string DslTypeName(GpuType t) => t switch
    {
        GpuType.Float => "float", GpuType.Int => "int", GpuType.UInt => "uint", GpuType.Bool => "bool",
        GpuType.Float2 => "float2", GpuType.Float3 => "float3", GpuType.Float4 => "float4", GpuType.Matrix => "matrix", _ => throw new InvalidOperationException()
    };
}
