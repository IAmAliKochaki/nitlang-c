func riskyOperation() = {
    throw "invalid value"
}

func process() = {
    riskyOperation()
    print("unreachable")
}

try {
    process()
} catch e {
    print("caught", e)
}

print("continued")
