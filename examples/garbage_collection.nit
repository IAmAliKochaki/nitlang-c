class Node {
    let value:int
    let link:Node

    func init(n:int) = {
        this.value = n
        this.link = this
    }

    func read():int = { return this.value }
}

func makeCounter(initial:int):(int) -> int = {
    let total = initial
    func add(n:int):int = {
        total = total + n
        return total
    }
    return add
}

let counter = makeCounter(10)
let read = new Node(7).read

for i in range(0, 3000) {
    let first = new Node(i)
    let second = new Node(i + 1)
    first.link = second
    second.link = first
    let trash = [first, second]
    makeCounter(i)
}

print("kept", counter(5), read())
