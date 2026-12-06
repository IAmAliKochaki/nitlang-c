#!/bin/sh
set -eu

nitlang=${1:-./nitlang}
workdir=$(mktemp -d build/desugar-test.XXXXXXXX)
trap 'rm -rf "$workdir"' EXIT HUP INT TERM

printf '0\n2\n4\nshort-circuit false\n' > "$workdir/expected"
"$nitlang" examples/desugaring.nit > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/ast.nit" <<'VALID'
for i in range(0, 2) { print(i) }
let selected = false and 1 < 2
VALID

cat > "$workdir/expected" <<'EXPECTED'
(program
  (for i (range 0 2) (block (call print i)))
  (let selected (and false (< 1 2))))
EXPECTED
"$nitlang" --ast "$workdir/ast.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/expected" <<'EXPECTED'
(program
  (block (let @range.cursor:int 0) (let @range.end:int 2) (while (< @range.cursor @range.end) (block (let i @range.cursor) (block (call print i)) (= @range.cursor (+ @range.cursor 1)))))
  (let selected (if-expr false (< 1 2) false)))
EXPECTED
"$nitlang" --core-ast "$workdir/ast.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/loops.nit" <<'VALID'
let order = 0
func lower():int = {
    order = order * 10 + 1
    return -1
}
func upper():int = {
    order = order * 10 + 2
    return 2
}

let i = 99
let first = lambda () -> -99
let last = lambda () -> -99
for i in range(
    lower(),
    upper()
) {
    if i == -1 then { first = lambda () -> i }
    else { last = lambda () -> i }
    for i in range(i, i + 1) {
        print(i)
        i = 123
    }
}
print(i, first(), last(), order)

for i in range(4, 4) { print("unreachable") }
for i in range(4, 3) { print("unreachable") }
for i in range(9223372036854775806, 9223372036854775807) { print(i) }

func locate():int = {
    for k in range(0, 4) {
        if k == 2 then { return k }
    }
    return -1
}
print(locate())
VALID
printf '%s\n' '-1' '0' '1' '99 -1 1 12' '9223372036854775806' '2' > "$workdir/expected"
"$nitlang" "$workdir/loops.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/short.nit" <<'VALID'
let calls = 0
func tick():bool = {
    calls = calls + 1
    return true
}

let flag = true
let location = ref flag
location := flag and false and tick()
print(flag, calls)
flag = true and tick() and tick()
print(flag, calls)
print(map(lambda (x:int) -> x < 2 and x != 0, [0, 1, 2]))
VALID
printf '%s\n' 'false 0' 'true 2' '[false, true, false]' > "$workdir/expected"
"$nitlang" "$workdir/short.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

expect_error() {
    diagnostic=$1
    source_path="$workdir/error.nit"
    cat > "$source_path"
    if "$nitlang" "$source_path" > "$workdir/actual" 2> "$workdir/error"; then
        printf 'Expected failure matching %s\n' "$diagnostic" >&2
        exit 1
    fi
    test ! -s "$workdir/actual"
    if ! grep -F "$diagnostic" "$workdir/error" > /dev/null; then
        cat "$workdir/error" >&2
        exit 1
    fi
}

expect_error 'Type Error: initializer does not match the variable type' <<'INVALID'
for i in range(false, 3) { print(i) }
INVALID
expect_error 'Type Error: initializer does not match the variable type' <<'INVALID'
for i in range(0, "three") { print(i) }
INVALID
expect_error 'Type Error: undefined identifier' <<'INVALID'
for i in range(1, 2) {}
print(i)
INVALID
expect_error 'Type Error: condition must have type bool' <<'INVALID'
print(1 and true)
INVALID
expect_error 'Type Error: conditional branches must have the same value type' <<'INVALID'
print("should not run")
print(false and 42)
INVALID
expect_error 'Runtime Error: division by zero' <<'INVALID'
print(true and 1 / 0 == 0)
INVALID
expect_error "Syntax Error: expected ',' after range start" <<'INVALID'
for i in range(1) { print(i) }
INVALID
