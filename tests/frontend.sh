#!/bin/sh
set -eu

nitlang=${1:-./nitlang}
workdir=$(mktemp -d build/frontend-test.XXXXXXXX)
trap 'rm -rf "$workdir"' EXIT HUP INT TERM

cat > "$workdir/expected" <<'EXPECTED'
(program
  (let age:int (+ 10 (* 20 3)))
  (let active:bool (>= age 18))
  (let name:string "Ali")
  (let visible (!= active false))
  (call print name visible))
EXPECTED
"$nitlang" --ast examples/basic.nit > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

printf 'print(\r\n  -(12 / 3 / 2),\r\n  true == false, "a\\"b"\r\n); print()\r\n' > "$workdir/multiline.nit"
cat > "$workdir/expected" <<'EXPECTED'
(program
  (call print (- (/ (/ 12 3) 2)) (== true false) "a\"b")
  (call print))
EXPECTED
"$nitlang" --ast "$workdir/multiline.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

: > "$workdir/empty.nit"
printf '(program)\n' > "$workdir/expected"
"$nitlang" --ast "$workdir/empty.nit" > "$workdir/actual"
diff -u "$workdir/expected" "$workdir/actual"

expect_error() {
    name=$1
    diagnostic=$2
    if "$nitlang" --ast "$workdir/$name.nit" > "$workdir/actual" 2> "$workdir/error"; then
        printf 'Expected failure for %s\n' "$name" >&2
        exit 1
    fi
    test ! -s "$workdir/actual"
    grep -Fx "$workdir/$name.nit:$diagnostic" "$workdir/error" > /dev/null
}

printf 'let x:int = 1\nprint(2, )\n' > "$workdir/syntax.nit"
expect_error syntax '2:10: Syntax Error: expected expression'
printf 'let s = "hello\n' > "$workdir/string.nit"
expect_error string '1:9: Syntax Error: unterminated string literal'
printf 'print(1) @\n' > "$workdir/character.nit"
expect_error character '1:10: Syntax Error: unexpected character'
printf 'print(1)\000print(2)' > "$workdir/nul.nit"
expect_error nul '1:9: Syntax Error: unexpected character'
if "$nitlang" --ast "$workdir/missing.nit" > "$workdir/actual" 2> "$workdir/error"; then
    printf 'Expected failure for missing file\n' >&2
    exit 1
fi
test ! -s "$workdir/actual"
grep -F "$workdir/missing.nit: Input Error:" "$workdir/error" > /dev/null
