# Garbage collection

The tree-walk interpreter uses a non-moving mark-and-sweep heap for runtime
environments, lists, and class instances. Source text, syntax trees, semantic
analysis data, temporary argument arrays, and the VM keep their existing
lifetimes.

A collection starts before an allocation would exceed the current heap
threshold. The initial threshold is 64 KiB. After a sweep, the threshold is
the larger of 64 KiB and twice the reachable heap size. The threshold is a
trigger, so a program that keeps more data reachable can still grow its heap.

The collector marks the global and active environments plus temporary roots
kept by the evaluator. These include suspended callers, evaluated arguments,
partially built lists or objects, and assignment destinations that must
survive evaluation of a right-hand side. It then traces the reachable graph
using an explicit worklist. Environments trace their parents and cells.
Objects and lists trace their contents. Closures trace their captured
environment and any method receiver. A reference records an owning
environment and a slot, so the owner stays alive as long as the reference is
reachable. The sweep releases unmarked allocations, including unreachable
cycles.

Run the example with:

```sh
./nitlang --gc-stats examples/garbage_collection.nit
```

The program prints the values of a surviving closure and bound method.
The statistics on standard error show collection count, number of allocations
reclaimed during execution, accounted heap bytes just before shutdown, and
peak heap bytes. The entire heap is released when the interpreter exits.
