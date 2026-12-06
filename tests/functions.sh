#!/bin/sh
set -eu

nitlang=${1:-./nitlang}
workdir=$(mktemp -d build/functions-test.XXXXXXXX)
trap 'rm -rf "$workdir"' EXIT HUP INT TERM

printf 'sum 30\nfactorial 120\n' > "$workdir/expected"
"$nitlang" examples/functions.nit > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/valid.nit" <<'VALID'
let global = 10

func lexical():int = { return global }

func caller():int = {
    let global = 99
    return lexical()
}

func increment():int = {
    global = global + 1
    return global
}

func pair(
    first:int,
    second:int
):int = {
    first = first * 100
    return first + second
}

func frames(n:int):int = {
    let current = n
    if n == 0 then { return 0 }
    let rest = frames(n - 1)
    return current + rest
}

func loop_return(x:int):int = {
    while true do {
        if x > 0 then { return x }
        x = x + 1
    }
}

func skip() = {
    if true then { return }
    print("unreachable")
}

let original = caller()
print(original, pair(increment(), increment()), global, loop_return(-1), frames(4))
global = increment()
skip()
print(global)
VALID
printf '10 1112 12 1 10\n13\n' > "$workdir/expected"
"$nitlang" "$workdir/valid.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

printf 'func identity(x:int):int = { return x }\nprint(identity(1))\n' > "$workdir/ast.nit"
cat > "$workdir/expected" <<'EXPECTED'
(program
  (func identity (x:int):int (block (return x)))
  (call print (call identity 1)))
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

expect_error '2:1: Type Error: wrong number of arguments' <<'INVALID'
func identity(x:int):int = { return x }
identity()
INVALID
expect_error '2:1: Type Error: wrong number of arguments' <<'INVALID'
func identity(x:int):int = { return x }
identity(1, 2)
INVALID
expect_error '3:10: Type Error: argument type does not match parameter' <<'INVALID'
func identity(x:int):int = { return x }
print("should not run")
identity(false)
INVALID
expect_error '1:27: Type Error: return value does not match' <<'INVALID'
func bad():int = { return "bad" }
INVALID
expect_error '1:20: Type Error: return requires a value' <<'INVALID'
func bad():int = { return }
INVALID
expect_error '1:6: Type Error: function can reach its end' <<'INVALID'
func bad(flag:bool):int = { if flag then { return 1 } }
INVALID
expect_error '1:1: Type Error: return is only allowed' <<'INVALID'
return 1
INVALID
expect_error '1:17: Type Error: name already declared' <<'INVALID'
func bad(x:int, x:int) = {}
INVALID
expect_error '1:24: Syntax Error: expected' <<'INVALID'
func bad(x:int):bool = 1
INVALID

expect_error 'Runtime Error: division by zero' <<'INVALID'
func fail():int = { return 1 / 0 }
print(fail())
INVALID

expect_error 'Runtime Error: execution nesting limit exceeded' <<'INVALID'
func forever():int = { return forever() }
forever()
INVALID
