#!/bin/sh
set -eu

nitlang=${1:-./nitlang}
workdir=$(mktemp -d build/bytecode-test.XXXXXXXX)
trap 'rm -rf "$workdir"' EXIT HUP INT TERM

compare_runs() {
    "$nitlang" "$1" > "$workdir/interpreter"
    "$nitlang" --vm "$1" > "$workdir/vm"
    diff -u "$workdir/interpreter" "$workdir/vm"
}

for example in basic control_flow desugaring bytecode; do
    compare_runs "examples/$example.nit"
done
printf 'sum 4\nshort-circuit false\n' > "$workdir/expected"
diff -u "$workdir/expected" "$workdir/vm"

cat > "$workdir/operators.nit" <<'VALID'
let x:int = 2
let active:bool = x >= 2
let label:string = "a\t"
{
    let x = x + 3
    print(x * 2 - 3, 10 / -x, -x, active)
}
if x <= 1 then { print("unreachable") }
else { print(x == 2, x != 3, x > 1, x < 3, label == "a	") }

while x < 5 do {
    let saved = x
    x = x + 1
    print(saved, x)
}
print(-9223372036854775808, 9223372036854775807)
print(false and 9223372036854775808 == 1)
print()
2 + 3
VALID
compare_runs "$workdir/operators.nit"
cat > "$workdir/expected" <<'EXPECTED'
7 -2 -5 true
true true true true true
2 3
3 4
4 5
-9223372036854775808 9223372036854775807
false

EXPECTED
diff -u "$workdir/expected" "$workdir/vm"

: > "$workdir/empty.nit"
compare_runs "$workdir/empty.nit"
test ! -s "$workdir/vm"

printf 'let x = 1\nwhile x < 3 do { x = x + 1 }\nprint(x)\n' > "$workdir/compiled.nit"
cat > "$workdir/expected" <<'EXPECTED'
slots 1
0000  CONSTANT 0  1
0001  STORE 0
0002  LOAD 0
0003  CONSTANT 1  3
0004  LT
0005  JUMP_IF_FALSE 11
0006  LOAD 0
0007  CONSTANT 2  1
0008  ADD
0009  STORE 0
0010  JUMP 2
0011  LOAD 0
0012  PRINT 1
0013  HALT
EXPECTED
"$nitlang" --bytecode "$workdir/compiled.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

compare_errors() {
    diagnostic=$1
    input="$workdir/errors.nit"
    cat > "$input"
    interpreter_status=0
    vm_status=0
    "$nitlang" "$input" > "$workdir/interpreter" 2> "$workdir/interpreter-error" ||
        interpreter_status=$?
    "$nitlang" --vm "$input" > "$workdir/vm" 2> "$workdir/vm-error" ||
        vm_status=$?
    test "$interpreter_status" -eq 1
    test "$vm_status" -eq "$interpreter_status"
    diff -u "$workdir/interpreter" "$workdir/vm"
    diff -u "$workdir/interpreter-error" "$workdir/vm-error"
    grep -F "$diagnostic" "$workdir/vm-error" > /dev/null
}

compare_errors 'Runtime Error: division by zero' <<'INVALID'
print("before")
let z = 0
print("unreachable", 1 / z)
INVALID
compare_errors 'Runtime Error: integer overflow' <<'INVALID'
let min = -9223372036854775808
print(-min)
INVALID
compare_errors 'Runtime Error: integer literal out of range' <<'INVALID'
print(9223372036854775808)
INVALID
compare_errors 'Type Error: arithmetic requires int operands' <<'INVALID'
print("unreachable")
print(10 + "hello")
INVALID

cat > "$workdir/unsupported.nit" <<'VALID'
print("works in the interpreter")
let xs = [1, 2]
print(xs)
VALID
printf 'works in the interpreter\n[1, 2]\n' > "$workdir/expected"
"$nitlang" "$workdir/unsupported.nit" > "$workdir/interpreter"
diff -u "$workdir/expected" "$workdir/interpreter"

for mode in vm bytecode; do
    if "$nitlang" "--$mode" "$workdir/unsupported.nit" > "$workdir/vm" 2> "$workdir/vm-error"; then
        printf 'Expected the bytecode compiler to reject unsupported code\n' >&2
        exit 1
    fi
    test ! -s "$workdir/vm"
    grep -F 'Bytecode Error: expression is outside the VM subset' "$workdir/vm-error" > /dev/null
done
