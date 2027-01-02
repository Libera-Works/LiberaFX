namespace LiberaFx.Converter.Ir;

/// <summary>What the passes know about an operation. They ask these and never its number or name.</summary>
[Flags]
public enum IrFlags
{
    None = 0,
    /// <summary>Each lane of the result comes from the same lanes of the inputs.</summary>
    LaneByLane = 2,
    /// <summary>It reads the particle (or the point) that the program runs for.</summary>
    ReadsParticle = 4,
    /// <summary>Its value comes from outside of the program: a uniform, a field, a point set, the depth. The inputs do not decide it.</summary>
    ReadsOutside = 8,
    /// <summary>It does more than give a value: a write, an event. No pass moves or removes it, and what it reads is needed.</summary>
    HasEffect = 16,
    /// <summary>Of an effect: made twice in one region it does the same as once, so an equal one may go.</summary>
    Idempotent = 32,
    /// <summary>It is a number that is known now: its <see cref="IrInstruction.Words"/>.</summary>
    Constant = 64,
    /// <summary>It takes one lane out of a vector (the first of its words says which) and calculates nothing.</summary>
    Lane = 128,
    /// <summary>It gives no value, so it needs no register: a write.</summary>
    NoValue = 256,
    /// <summary>With some inputs its value is one of them as it is (x + 0, x * 1). The target says when.</summary>
    PassesOn = 512,
    /// <summary>It takes its value from what the instruction of its first input left behind, so it stands right behind that one or behind others that follow it.</summary>
    Follows = 1024,
    /// <summary>Of an effect: only the inputs decide its value, so as a line of a content it may be calculated ahead, and goes when nobody reads it (#648). For everything else it stays an effect.</summary>
    Ahead = 2048
}

/// <summary>An operation of the catalogue as one target has it. The CPU has a number for each combination of types, so two instructions of one operation can have two.</summary>
/// <param name="Number">What stands for it in the package of the target.</param>
public readonly record struct IrOperation(IrOp Op, uint Number, IrFlags Flags)
{
    /// <summary>It stands in the program only; the package has no instruction for it.</summary>
    public const uint NoNumber = uint.MaxValue;

    public bool HasNumber => Number != NoNumber;
    public bool Is(IrFlags flag) => (Flags & flag) != 0;
    public bool Equals(IrOperation other) => Op == other.Op && Number == other.Number;
    public override int GetHashCode() => HashCode.Combine(Op, Number);
}
