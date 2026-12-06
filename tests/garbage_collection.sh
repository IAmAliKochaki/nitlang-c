#!/bin/sh
set -eu

nitlang=${1:-./nitlang}
workdir=$(mktemp -d build/gc-test.XXXXXXXX)
trap 'rm -rf "$workdir"' EXIT HUP INT TERM

printf 'kept 15 7\n' > "$workdir/expected"
"$nitlang" --gc-stats examples/garbage_collection.nit > "$workdir/actual" 2> "$workdir/stats"
diff -u "$workdir/expected" "$workdir/actual"
awk '
    $1 == "GC" {
        split($2, collections, "=")
        split($3, reclaimed, "=")
        split($5, peak, "=")
        ok = (collections[2] + 0 > 1 && reclaimed[2] + 0 > 3000 && peak[2] + 0 < 262144)
    }
    END { exit !ok }
' "$workdir/stats"

cat > "$workdir/temporary.nit" <<'VALID'
func noise():int = {
    for i in range(0, 1000) {
        let discard = [i, i + 1]
    }
    return 3
}

func makeCounter(initial:int):(int) -> int = {
    func add(n:int):int = { return initial + n }
    return add
}
print(makeCounter(40)(noise()))

func keepFirst(first:[int], second:[int]):[int] = { return first }
print(keepFirst([10], [noise()]), [[11], [noise()]])
print(map(lambda (n:int) -> [n, noise()], [1, 2]))

func makeRef(initial:int):ref int = {
    let local = initial
    return ref local
}
let pointer = makeRef(1)
func replace():int = {
    pointer = makeRef(2)
    return noise()
}
pointer := replace()
pointer := noise()

class Box {
    let numbers:[int]
    let value:int = noise()
    func init(initial:[int]) = { this.numbers = initial }
    func read():[int] = { return this.numbers }
}
print(new Box([7, 8]).read())
new Box([3]).value = noise()
let getter = new Box([9]).read

let retained = lambda () -> "missing"
try { throw "saved in catch" } catch message {
    retained = lambda () -> message
}
noise()
print(getter(), retained())
VALID
cat > "$workdir/expected" <<'EXPECTED'
43
[10] [[11], [3]]
[[1, 3], [2, 3]]
[7, 8]
[9] saved in catch
EXPECTED
"$nitlang" "$workdir/temporary.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/chain.nit" <<'VALID'
class Chain {
    let previous:Chain
    let value:int
    func init(n:int) = {
        this.previous = this
        this.value = n
    }
}
let item = new Chain(0)
for i in range(1, 3000) {
    let next = new Chain(i)
    next.previous = item
    item = next
}

while item.value > 0 do { item = item.previous }
print(item.value)
VALID
printf '0\n' > "$workdir/expected"
"$nitlang" "$workdir/chain.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"
