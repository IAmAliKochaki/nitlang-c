let x:int = 0
while x < 3 do {
    if x == 1 then {
        let x = "inside"
        print(x)
    } else {
        print(x)
    }
    x = x + 1
}
print("done", x)
