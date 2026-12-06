#!/bin/sh
set -eu

nitlang=${1:-./nitlang}
workdir=$(mktemp -d build/exceptions-test.XXXXXXXX)
trap 'rm -rf "$workdir"' EXIT HUP INT TERM

printf 'caught invalid value\ncontinued\n' > "$workdir/expected"
"$nitlang" examples/exceptions.nit > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/nested.nit" <<'VALID'
let e = "outside"
let remembered = lambda () -> e

func fail(n:int):int = {
    if n == 0 then { throw "deep" }
    else { return 1 + fail(n - 1) }
}

try {
    try {
        print("unreachable", fail(4))
    }
    catch e {
        remembered = lambda () -> e
        print("inner", e)
        throw e
    }
} catch e {
    print("outer", e)
}
print(remembered(), e)
try { print("normal") } catch e { print("unreachable", e) }
VALID
printf 'inner deep\nouter deep\ndeep outside\nnormal\n' > "$workdir/expected"
"$nitlang" "$workdir/nested.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/returns.nit" <<'VALID'
func recover(flag:bool):int = {
    try {
        if flag then { throw "flag" }
        return 2
    } catch e {
        if e == "flag" then { return 3 }
        throw e
    }
}

func noThrow():int = {
    try { return 5 }
    catch e { print("unreachable", e) }
}

let result = 0
for i in range(0, 3) {
    try {
        if i == 1 and true then { throw "iteration" }
        result = result + i
    } catch e {
        print(i, e)
    }
}
print(recover(true), recover(false), noThrow(), result)
VALID
printf '1 iteration\n3 2 5 2\n' > "$workdir/expected"
"$nitlang" "$workdir/returns.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/calls.nit" <<'VALID'
func fail():int = { throw "evaluating argument" }
try {
    print(1, fail(), 2)
} catch e {
    print(e)
}

try {
    print(map(lambda (x:int) -> fail(), [1]))
} catch e {
    print("map", e)
}

class Box {
    func init() = { throw "constructor" }
}
try {
    let box = new Box()
} catch e {
    print(e)
}
VALID
printf 'evaluating argument\nmap evaluating argument\nconstructor\n' > "$workdir/expected"
"$nitlang" "$workdir/calls.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

printf 'try { throw "x" } catch err { print(err) }\n' > "$workdir/ast.nit"
cat > "$workdir/expected" <<'EXPECTED'
(program
  (try (block (throw "x")) (catch err (block (call print err)))))
EXPECTED
"$nitlang" --core-ast "$workdir/ast.nit" > "$workdir/actual"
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

expect_error ':2:5: Runtime Error: uncaught exception: "invalid value"' <<'INVALID'
func fail() = {
    throw "invalid value"
}
fail()
INVALID
expect_error 'Runtime Error: uncaught exception: "second"' <<'INVALID'
try { throw "first" } catch e { throw "second" }
INVALID
expect_error "Type Error: 'throw' requires a string value" <<'INVALID'
try { throw 42 } catch e { print(e) }
INVALID
expect_error 'Type Error: undefined identifier' <<'INVALID'
try {} catch e {}
print(e)
INVALID
expect_error 'Type Error: undefined identifier' <<'INVALID'
try { let local = "try" } catch e { print(local) }
INVALID
expect_error 'Runtime Error: division by zero' <<'INVALID'
try { print(1 / 0) } catch e { print("unreachable") }
INVALID
expect_error "Syntax Error: expected 'catch' after try block" <<'INVALID'
try {}
INVALID
expect_error "Syntax Error: expected exception name after 'catch'" <<'INVALID'
try {} catch {}
INVALID
