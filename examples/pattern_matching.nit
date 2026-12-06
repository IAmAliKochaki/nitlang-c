func describe(code:int):string = {
    return match code {
        200 -> "ok"
        404 -> "missing"
        _ -> "unknown"
    }
}

let retry = match false {
    true -> "try again"
    false -> "done"
}

print(describe(200), describe(404), describe(-1))
print(retry)
