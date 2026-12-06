# NITLang

NITLang is a small statically typed programming language implemented in C17 for a Programming Languages Design course. It has a tree-walk interpreter and a stack-based bytecode VM for the core subset.

## Build and run

Requires a C17 compiler and Make.

```sh
make
make test
./nitlang examples/functional.nit
./nitlang --vm examples/bytecode.nit
```

The interpreter supports lexical scope, recursion, closures, lists and `map`, references, classes with single inheritance and dynamic dispatch, and exceptions. The two extensions are literal pattern matching and mark-and-sweep garbage collection.

Use `--ast` or `--core-ast` to inspect the syntax tree before or after desugaring. Use `--bytecode` to list the instructions for a VM-compatible program or `--gc-stats` to run the interpreter with heap statistics.

## Documentation

- [Technical report](docs/report.md)
- [Bytecode instruction set](docs/bytecode.md)
- [Pattern matching](docs/pattern-matching.md)
- [Garbage collection](docs/garbage-collection.md)
- [Contributions](CONTRIBUTIONS.md)
