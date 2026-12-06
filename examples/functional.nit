let a = 10
let b = ref a
b := 20
print("reference", a)

func makeAdder(x:int) = {
    return lambda (y:int) -> x + y
}
let addFive = makeAdder(5)
print("closure", addFive(3))

let numbers = [1, 2, 3, 4]
let doubled
    = map(lambda (x:int) -> x * 2, numbers)
print("map", doubled)
