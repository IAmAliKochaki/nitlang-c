func add(a:int, b:int):int = {
    return a + b
}

func fact(n:int):int = {
    if n == 0 then {
        return 1
    } else {
        return n * fact(n - 1)
    }
}

func show(label:string, value:int) = {
    print(label, value)
}

show("sum", add(10, 20))
show("factorial", fact(5))
