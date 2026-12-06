class Point {
    let x:int
    let y:int

    func init(a:int, b:int) = {
        this.x = a
        this.y = b
    }

    func move(dx:int, dy:int) = {
        this.x = this.x + dx
        this.y = this.y + dy
    }
}

class Animal {
    func speak():string = { return "..." }
}

class Dog extends Animal {
    func speak():string = { return "Woof" }
}

let point = new Point(2, 3)
point.move(1, 1)
print("point", point.x, point.y)

let animal:Animal = new Dog()
print(animal.speak())
