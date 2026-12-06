#!/bin/sh
set -eu

nitlang=${1:-./nitlang}
workdir=$(mktemp -d build/objects-test.XXXXXXXX)
trap 'rm -rf "$workdir"' EXIT HUP INT TERM

printf 'point 3 4\nWoof\n' > "$workdir/expected"
"$nitlang" examples/objects.nit > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/inheritance.nit" <<'VALID'
let events = 0

func note(event:int):int = {
    events = events * 10 + event
    return event
}

class Base {
    let id:int
    let first:int = note(3)
    func init(value:int) = {
        this.id = value
        note(5)
    }
    func label():string = { return "base" }
    func relay():string = { return this.label() }
}

class Child extends Base {
    let second:int = note(4) + this.first
    func label():string = { return "child" }
    func capture():() -> int = {
        return lambda () -> this.id
    }
}

class Grandchild extends Child {
    func init(x:int, y:int) = {
        this.id = x + y
    }
}

func recast(value:Base):Base = { return value }

let concrete = new Child(note(1))
let a:Base = recast(concrete)
let label = a.label
let read = concrete.capture()
print(a.relay(), label(), read(), concrete.second, events)
a.id = 8
print(read(), concrete.id)
let other = new Grandchild(2, 4)
print(other.label(), other.id, a.id, events)

class Holder {
    let item:Base
    func init(value:Base) = { this.item = value }
}
let h = new Holder(other)
h.item.id = 10
print(h.item.label(), other.id)
VALID
printf 'child child 1 7 1345\n8 8\nchild 6 8 134534\nchild 10\n' > "$workdir/expected"
"$nitlang" "$workdir/inheritance.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/context.nit" <<'VALID'
class Empty {
    func run() = { print("empty") }
}
new Empty().run()
VALID
printf 'empty\n' > "$workdir/expected"
"$nitlang" "$workdir/context.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

cat > "$workdir/ast.nit" <<'VALID'
class Meter {
    let valid:bool = true and true
    func init() = { this.valid = false }
}
print(new Meter().valid)
VALID
cat > "$workdir/expected" <<'EXPECTED'
(program
  (class Meter (field valid:bool (if-expr true true false)) (func init () (block (= (. this valid) false))))
  (call print (. (new Meter) valid)))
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

expect_error 'Type Error: wrong number of arguments' <<'INVALID'
class Box { func init(n:int) = {} }
new Box()
INVALID
expect_error 'Type Error: argument type does not match parameter' <<'INVALID'
class Box { func init(n:int) = {} }
new Box("invalid")
INVALID
expect_error 'Type Error: argument type does not match parameter' <<'INVALID'
class Box { func write(n:int) = {} }
new Box().write(false)
INVALID
expect_error 'Type Error: assignment does not match the field type' <<'INVALID'
class Box { let value:int = 1 }
let box = new Box()
box.value = false
INVALID
expect_error 'Type Error: initializer does not match the field type' <<'INVALID'
class Box { let value:int = false }
INVALID
expect_error 'Type Error: unknown member on the receiver' <<'INVALID'
class Parent {}
class Child extends Parent { let extra:int = 1 }
let value:Parent = new Child()
print(value.extra)
INVALID
expect_error 'Type Error: initializer does not match the variable type' <<'INVALID'
class Parent {}
class Child extends Parent {}
let value:Child = new Parent()
INVALID
expect_error 'Type Error: override must preserve the inherited method signature' <<'INVALID'
class Parent { func read(id:int):int = { return id } }
class Child extends Parent { func read(id:string):int = { return 1 } }
INVALID
expect_error 'Type Error: override must preserve the inherited method signature' <<'INVALID'
class Parent { func read():int = { return 1 } }
class Child extends Parent { func read():bool = { return true } }
INVALID
expect_error 'Type Error: return value does not match the function return type' <<'INVALID'
class Box { func init() = { return 1 } }
INVALID
expect_error 'Type Error: member conflicts with an inherited field or method' <<'INVALID'
class Parent { let id:int = 1 }
class Child extends Parent { let id:int = 2 }
INVALID
expect_error 'Type Error: superclass must be declared before its subclass' <<'INVALID'
class Child extends Missing {}
INVALID
expect_error "Type Error: 'this' is only available in a class" <<'INVALID'
print(this)
INVALID
expect_error "Type Error: a constructor can only be called with 'new'" <<'INVALID'
class Foo { func init() = {} }
new Foo().init()
INVALID
expect_error 'Runtime Error: field is not initialized' <<'INVALID'
class Foo { let n:int }
print(new Foo().n)
INVALID
