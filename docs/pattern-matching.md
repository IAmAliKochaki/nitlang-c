# Pattern matching

`match` is an expression in the tree-walk interpreter.

```text
let label = match code {
    200 -> "ok"
    404 -> "missing"
    _ -> "unknown"
}
```

The interpreter evaluates the subject once and evaluates the body of the first
matching arm. Arms are separated by a newline, a comma, or a semicolon. Literal
patterns support signed integers, booleans, and strings. They use the same
value equality as `==`, including string escape decoding. The wildcard `_`
matches any value of the subject type and appears last.

The type checker verifies that each literal has the subject's type, that
patterns are unique, and that arm results have compatible types. An integer
or string match requires a wildcard. A boolean match can cover both literal
values. All bodies are type-checked, including bodies skipped at runtime.

Run `./nitlang examples/pattern_matching.nit` for the demonstration. See
`tests/pattern_matching.sh` for single evaluation, short-circuiting of skipped
arms, exhaustive boolean matches, and rejected patterns.
