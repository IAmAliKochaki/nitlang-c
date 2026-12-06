#!/bin/sh
set -eu

nitlang=${1:-./nitlang}
workdir=$(mktemp -d build/match-test.XXXXXXXX)
trap 'rm -rf "$workdir"' EXIT HUP INT TERM

printf 'ok missing unknown\ndone\n' > "$workdir/expected"
"$nitlang" examples/pattern_matching.nit > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/valid.nit" <<'VALID'
let calls = 0
func next():int = {
    calls = calls + 1
    return -2
}
func fail():int = { throw "unselected arm" }

let picked = match next() {
    -2 -> 5
    0 -> fail()
    _ -> 1 / 0
}
print(picked, calls)
print(match "a\t" { "a	" -> "decoded", _ -> "unreachable" })
print(match -9223372036854775808 { -9223372036854775808 -> "minimum"; _ -> "other" })
print(match true { true -> false and 1 / 0 == 0, false -> true, })
print(map(lambda (x:int) -> match x { 1 -> 10, _ -> x }, [1, 2, 3]))
print(match 0 { 0 -> match false { true -> 4, false -> 5 }, _ -> 6 })
match false { true -> print("unreachable"), false -> print("selected") }

try {
    print(match 2 { 2 -> fail(), _ -> 0 })
} catch e {
    print("caught", e)
}
VALID
cat > "$workdir/expected" <<'EXPECTED'
5 1
decoded
minimum
false
[10, 2, 3]
5
selected
caught unselected arm
EXPECTED
"$nitlang" "$workdir/valid.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

printf 'match -1 { -1 -> true and false, _ -> true }\n' > "$workdir/ast.nit"
cat > "$workdir/expected" <<'EXPECTED'
(program
  (match (- 1) (arm -1 (if-expr true false false)) (arm _ true)))
EXPECTED
"$nitlang" --core-ast "$workdir/ast.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

expect_error() {
    diagnostic=$1
    input="$workdir/error.nit"
    cat > "$input"
    if "$nitlang" "$input" > "$workdir/actual" 2> "$workdir/error"; then
        printf 'Expected failure matching %s\n' "$diagnostic" >&2
        exit 1
    fi
    test ! -s "$workdir/actual"
    if ! grep -F "$diagnostic" "$workdir/error" > /dev/null; then
        cat "$workdir/error" >&2
        exit 1
    fi
}

expect_error 'Type Error: non-exhaustive match requires a wildcard arm' <<'INVALID'
let chosen = match 1 { 1 -> 1 }
INVALID
expect_error 'Type Error: non-exhaustive match requires a wildcard arm' <<'INVALID'
let chosen = match true { true -> 1 }
INVALID
expect_error 'Type Error: duplicate match pattern' <<'INVALID'
let chosen = match 0 { 0 -> 1, -0 -> 2, _ -> 3 }
INVALID
expect_error 'Type Error: duplicate match pattern' <<'INVALID'
let chosen = match "a\t" { "a\t" -> 1, "a	" -> 2, _ -> 3 }
INVALID
expect_error 'Type Error: wildcard pattern must be last' <<'INVALID'
let chosen = match 0 { _ -> 1, 0 -> 2 }
INVALID
expect_error 'Type Error: pattern type does not match the subject' <<'INVALID'
let chosen = match 0 { "0" -> 1, _ -> 2 }
INVALID
expect_error 'Type Error: match arms must have compatible result types' <<'INVALID'
print("unreachable")
let chosen = match 0 { 0 -> 1, _ -> "two" }
INVALID
expect_error 'Type Error: integer literal out of range' <<'INVALID'
let chosen = match 0 { 9223372036854775808 -> 1, _ -> 2 }
INVALID
expect_error 'Type Error: match subject must be int, bool, or string' <<'INVALID'
let chosen = match [1] { _ -> 0 }
INVALID
expect_error 'Syntax Error: expected at least one match arm' <<'INVALID'
let chosen = match 0 {}
INVALID
expect_error 'Syntax Error: expected literal pattern or' <<'INVALID'
let chosen = match 0 { name -> 1, _ -> 2 }
INVALID

printf 'let chosen = match 0 { _ -> 1 }\n' > "$workdir/vm.nit"
if "$nitlang" --vm "$workdir/vm.nit" > "$workdir/actual" 2> "$workdir/error"; then
    printf 'Expected the VM to reject match\n' >&2
    exit 1
fi
test ! -s "$workdir/actual"
grep -F 'Bytecode Error: match is outside the VM subset' "$workdir/error" > /dev/null
