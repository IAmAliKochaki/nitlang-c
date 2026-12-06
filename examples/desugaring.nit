for i in range(0, 5) {
    if i >= 0 and i / 2 * 2 == i then {
        print(i)
    }
}

print("short-circuit", false and 1 / 0 == 0)
