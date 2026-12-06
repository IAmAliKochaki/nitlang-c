#!/bin/sh
set -eu

nitlang=${1:-./nitlang}
workdir=$(mktemp -d build/interpreter-test.XXXXXXXX)
trap 'rm -rf "$workdir"' EXIT HUP INT TERM

printf 'Ali true\n' > "$workdir/expected"
"$nitlang" examples/basic.nit > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

printf '0\ninside\n2\ndone 3\n' > "$workdir/expected"
"$nitlang" examples/control_flow.nit > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/valid.nit" <<'VALID'
let x = 5
{
    let x = x + 1
    x = x * 2
    print(x)
}
if x <= 4 then { print("unreachable") }
else { print(x >= 5, x > 4, x != 0) }
if false then { print(1 / 0) }
print(10 - 2 * 3, 5 / 2, -5 / 2, -9223372036854775808, 9223372036854775807)
print("a\t" == "a	", "x" != "y", "line\nnext", "quote: \"")
VALID
cat > "$workdir/expected" <<'EXPECTED'
12
true true true
4 2 -2 -9223372036854775808 9223372036854775807
true true line
next quote: "
EXPECTED
"$nitlang" "$workdir/valid.nit" > "$workdir/actual"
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
    grep -F "$source_path:$diagnostic" "$workdir/error" > /dev/null
}

expect_error '2:13: Type Error: initializer' <<'INVALID'
print("should not run")
let x:int = "hello"
INVALID
expect_error '2:5: Type Error: assignment' <<'INVALID'
let x = 1
x = false
INVALID
expect_error '2:7: Type Error: undefined identifier' <<'INVALID'
{ let x = 1 }
print(x)
INVALID
expect_error '2:7: Type Error: undefined identifier' <<'INVALID'
let x = 1
print(y)
INVALID
expect_error '1:8: Type Error: condition' <<'INVALID'
while  1 do {}
INVALID
expect_error '1:7: Type Error: ordering' <<'INVALID'
if "" < "" then {}
INVALID
expect_error '1:10: Type Error: arithmetic' <<'INVALID'
print(10 + "hello")
INVALID
expect_error '1:9: Type Error: equality' <<'INVALID'
print(1 == true)
INVALID
expect_error '1:12: Runtime Error: division by zero' <<'INVALID'
print(9, 1 / 0)
INVALID
expect_error '1:27: Runtime Error: integer overflow' <<'INVALID'
print(9223372036854775807 + 1)
INVALID
expect_error '1:28: Runtime Error: integer overflow' <<'INVALID'
print(-9223372036854775808 / -1)
INVALID
expect_error '1:28: Runtime Error: integer overflow' <<'INVALID'
print(-9223372036854775808 * -1)
INVALID
expect_error '1:7: Runtime Error: integer literal out of range' <<'INVALID'
print(9223372036854775808)
INVALID
