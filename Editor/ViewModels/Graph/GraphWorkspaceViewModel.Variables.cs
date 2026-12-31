using LiberaFx.Converter.Ir;
using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#359: Variable cards and the Read and Set cards that name them stay together, in one undo step.</summary>
public sealed partial class GraphWorkspaceViewModel
{
    internal IEnumerable<string> VariableNames() => Nodes.Where(node => VariableSchema.IsDeclaration(node.BaseDefinition.Kind))
        .Select(VariableNameOf).Where(name => name.Length > 0).Distinct(StringComparer.Ordinal);

    private static string VariableNameOf(GraphNodeViewModel node) => VariableSchema.NameOf(node.Parameters, node.BaseDefinition.Kind);

    internal bool VariableNeedsMemory(GraphNodeViewModel variable) => IrVariables.Of(Nodes, node => node.BaseDefinition.Kind is var kind && !VariableSchema.Is(kind) ? null
        : VariableSchema.IsDeclaration(kind) ? new(IrVariableCardKind.Declares, VariableNameOf(node))
        : VariableSchema.IsSet(kind) ? new(IrVariableCardKind.Sets, VariableNameOf(node), Connections.Any(edge => edge.Target == node && edge.TargetPortId == "signal"))
        : new(IrVariableCardKind.Reads, VariableNameOf(node), Connections.Any(edge => edge.Source == node))).Any(item => item.Remembers && item.Name == VariableNameOf(variable));

    /// <summary>
    /// The parameters of a variable card after an edit. A new name or type of a Variable card goes to the cards that name it, and a
    /// Read or Set takes the type of the variable it names; the wires that a new type does not fit go (<paramref name="commands"/>).
    /// </summary>
    private IReadOnlyList<NodeParameterSnapshot> EditVariable(GraphNodeViewModel node, string id, IReadOnlyList<NodeParameterSnapshot> parameters, List<IUndoableCommand> commands)
    {
        var kind = node.BaseDefinition.Kind;
        if (id is not (VariableSchema.Name or VariableSchema.Type)) return parameters;
        var name = VariableSchema.NameOf(parameters, kind);
        void Unwire(GraphNodeViewModel card) => commands.AddRange(Connections.Where(edge => edge.Source == card && edge.SourcePortId == VariableSchema.Value ||
            edge.Target == card && edge.TargetPortId == VariableSchema.Value).Select(edge => (IUndoableCommand)new RemoveGraphConnectionCommand(this, edge)));
        if (VariableSchema.IsUse(kind))
        {
            var variable = Nodes.FirstOrDefault(item => VariableSchema.IsDeclaration(item.BaseDefinition.Kind) && VariableNameOf(item) == name);
            var type = VariableSchema.TypeOf(variable is null ? parameters : variable.Parameters);
            if (type != VariableSchema.TypeOf(node.Parameters)) Unwire(node);
            return VariableSchema.With(parameters, name, type);
        }
        var before = VariableNameOf(node);
        var now = VariableSchema.TypeOf(parameters);
        // With two cards of one name, the others keep the name's Read and Set cards.
        var shared = before.Length == 0 || Nodes.Any(item => item != node && VariableSchema.IsDeclaration(item.BaseDefinition.Kind) && VariableNameOf(item) == before);
        foreach (var use in shared ? [] : Nodes.Where(item => VariableSchema.IsUse(item.BaseDefinition.Kind) && VariableNameOf(item) == before).ToArray())
        {
            if (VariableSchema.TypeOf(use.Parameters) != now) Unwire(use);
            commands.Add(new SetNodeParametersCommand(use, use.Parameters, VariableSchema.With(use.Parameters, name, now), VariableSchema.Name));
        }
        return VariableSchema.With(parameters, name, now);
    }
}
