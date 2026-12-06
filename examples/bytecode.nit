let sum:int = 0

for i in range(1, 5) {
    if i < 4 and i != 2 then {
        sum = sum + i
    }
}

let label:string = "sum"
print(label, sum)
print("short-circuit", false and 1 / 0 == 0)
