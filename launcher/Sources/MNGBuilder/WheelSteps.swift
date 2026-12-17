import Foundation

/// How many cases a mouse wheel's events move the Cover Flow (user 2026-12-17: "封面 可以用 滚轮控制 左右移动"): turned
/// down or to the right, the next case (1); up or to the left, the one before (-1). A wheel that turns in notches moves a
/// case a notch, whatever size macOS gives it (its acceleration makes a notch 0.1 to many lines); a smooth one (a thumb
/// wheel, a mouse driver's smooth scrolling) moves one as it starts to turn, then one every `travelPerCase` points. Spun,
/// the cases go by no faster than one every `pause` seconds, so they are seen passing.
struct WheelSteps {
    static let travelPerCase = 40.0
    static let pause = 0.04
    static let rest = 0.25   // without an event this long, the wheel has stopped: the next one starts a new turn

    private var travel = 0.0
    private var direction = 0
    private var last = -Double.infinity      // the last event
    private var stepped = -Double.infinity   // the last case moved

    /// -1, 0 or 1 for an event: its deltas (the larger one counts), whether they are points (`fine`) or lines, its time.
    mutating func step(across: Double, down: Double, fine: Bool, at time: Double) -> Int {
        let delta = abs(across) > abs(down) ? across : down
        guard delta != 0 else { return 0 }
        let way = delta < 0 ? 1 : -1
        let fresh = way != direction || time - last > Self.rest
        direction = way
        last = time
        if !fresh {
            travel += abs(delta)
            guard !fine || travel >= Self.travelPerCase, time - stepped >= Self.pause else { return 0 }
        }
        travel = 0
        stepped = time
        return way
    }
}
