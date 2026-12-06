#!/bin/sh
set -eu

nitlang=${1:-./nitlang}
workdir=$(mktemp -d build/functional-test.XXXXXXXX)
trap 'rm -rf "$workdir"' EXIT HUP INT TERM

printf 'reference 20\nclosure 8\nmap [2, 4, 6, 8]\n' > "$workdir/expected"
"$nitlang" examples/functional.nit > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/closures.nit" <<'VALID'
let fallback = -1
let saved = ref fallback
let read = lambda () -> fallback
{
    let shared = 10
    saved = ref shared
    read = lambda () -> shared
}
let alias = saved
alias := 17
print(read(), fallback)

func makeCounter(initial:int):(int) -> int = {
    let count = initial
    func next(increment:int):int = {
        count = count + increment
        return count
    }
    return next
}

let a = makeCounter(1)
let b = makeCounter(10)
print(a(2), b(3), a(3))

let first = lambda () -> -1
let second = lambda () -> -1
let i = 0
while i < 2 do {
    let present = i
    if i == 0 then { first = lambda () -> present }
    else { second = lambda () -> present }
    i = i + 1
}
print(first(), second())

func write(location:ref int, value:int) = { location := value }
write(saved, 25)
print(read())

func countdown(n:int) = {
    if n > 0 then { countdown(n - 1) }
}
countdown(5)
VALID
printf '17 -1\n3 13 6\n0 1\n25\n' > "$workdir/expected"
"$nitlang" "$workdir/closures.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/lists.nit" <<'VALID'
func apply(f:(int) -> int, x:int):int = { return f(x) }
func pick(f:(int) -> int):(int) -> int = { return f }
func setFirst(values:[int]):[int] = { return map(lambda (n:int) -> n + 1, values) }

let typed:[int] = []
typed = setFirst(
    [1, 2, 3]
)
let callbacks = [lambda (x:int) -> x, lambda (x:int) -> x + 1]
let applied = map(lambda (f:(int) -> int) -> apply(f, 9), callbacks)
print(typed, applied, pick(lambda (y:int) -> y + 2)(3))

let state = 0
func next(x:int):int = {
    state = state + x
    return state
}
print(map(next, [3, 1, 2]), state)
print(map(next, []), state, [[], [3]], map(setFirst, [[1], [2, 3]]))
VALID
printf '[2, 3, 4] [9, 10] 5\n[3, 4, 6] 6\n[] 6 [[], [3]] [[2], [3, 4]]\n' > "$workdir/expected"
"$nitlang" "$workdir/lists.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/ast.nit" <<'VALID'
let f:(int) -> int = lambda (x:int) -> x + 1
let a = 10
let b = ref a
b := 20
print(map(f, [a]))
VALID
cat > "$workdir/expected" <<'EXPECTED'
(program
  (let f:(int)->int (lambda (x:int) (+ x 1)))
  (let a 10)
  (let b (ref a))
  (:= b 20)
  (call print (call map f (list a))))
EXPECTED
"$nitlang" --ast "$workdir/ast.nit" > "$workdir/actual"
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

expect_error 'Type Error: value does not match the referenced type' <<'INVALID'
let a = 10
let b = ref a
b := "wrong"
INVALID
expect_error "Type Error: ':=' requires a reference variable" <<'INVALID'
let x = 1
x := 2
INVALID
expect_error 'Type Error: reference to undefined identifier' <<'INVALID'
let a = ref missing
INVALID
expect_error 'Type Error: list elements must have one common value type' <<'INVALID'
print("should not run")
let mixed = [1, "x"]
INVALID
expect_error 'Type Error: list element type does not match map parameter' <<'INVALID'
print(map(lambda (x:int) -> x * 2, [true]))
INVALID
expect_error 'Type Error: map expects a one-parameter function that returns a value' <<'INVALID'
let mapped = map(lambda (x:int) -> print(x), [1])
INVALID
expect_error 'Type Error: argument type does not match parameter' <<'INVALID'
func apply(f:(int) -> int, x:int):int = { return f(x) }
apply(lambda (x:string) -> 0, 1)
INVALID
expect_error 'Type Error: wrong number of arguments' <<'INVALID'
let f = lambda (x:int) -> x * 2
f()
INVALID
expect_error 'Type Error: return value does not match the function return type' <<'INVALID'
func f(x:bool) = {
    if x then { return lambda (y:int) -> y }
    else { return 1 }
}
INVALID
expect_error 'Syntax Error: expected' <<'INVALID'
let a = [1, 2
INVALID
expect_error 'Runtime Error: division by zero' <<'INVALID'
print(map(lambda (x:int) -> 1 / x, [1, 0]))
INVALID
