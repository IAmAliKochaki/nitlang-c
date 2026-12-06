# Bytecode and VM

Build with `make`. Use `./nitlang --bytecode examples/bytecode.nit` to see the
instruction stream or `./nitlang --vm examples/bytecode.nit` to execute it.

The compiler receives the same desugared and type-checked AST used by the
interpreter. It emits an in-memory instruction stream and a constant pool.
Every instruction carries a source position for runtime diagnostics. The
disassembly lists zero-based instruction indexes and variable slots.

| Instructions | Effect |
| --- | --- |
| `CONSTANT i` | Push the value of literal `i` from the constant pool. |
| `LOAD n` | Push the value in variable slot `n`. |
| `STORE n` | Pop a value and assign it to variable slot `n`. |
| `POP` | Discard the result of a standalone expression. |
| `NEGATE` | Replace the top integer with its negation. |
| `ADD`, `SUB`, `MUL`, `DIV` | Pop right and left integers, then push the result. |
| `EQ`, `NE`, `LT`, `LE`, `GT`, `GE` | Pop right and left operands, then push the boolean result. |
| `JUMP pc` | Continue at instruction index `pc`. |
| `JUMP_IF_FALSE pc` | Pop a boolean and jump to `pc` if false. |
| `PRINT n` | Print the top `n` values in their evaluation order, then pop them. |
| `HALT` | End execution with an empty operand stack. |

Lexical bindings resolve to numbered slots at compile time. Every declaration
has its own slot, including shadowing declarations. Loop iterations execute
their declarations again. The compiler patches forward jumps once their
destination is known. A loop uses a conditional exit and a backward jump to
its condition. Both arms of a conditional expression leave one result on the
stack, so the lowered form of `and` preserves short-circuit evaluation.

Arithmetic uses checked signed 64-bit integers. The VM shares literal decoding,
arithmetic, comparisons, and printing with the interpreter. Integer literals are
decoded when their instruction executes, so an out-of-range literal in a skipped
branch has the same behavior on both execution paths.

The VM subset includes `int`, `bool`, `string`, arithmetic, comparisons, variables,
assignment, blocks, conditionals, loops, and `print`. It also accepts `for` and
`and` after desugaring. User-defined callables, objects, lists, references, and
exceptions use the tree-walk interpreter. The bytecode compiler reports a
`Bytecode Error` when a program uses a feature outside the subset.
