import keep


def test_starts_again_after_a_crash_and_ends_with_a_normal_end() -> None:
    codes = iter([5, 0xC0000005, 0])
    noted: list[int] = []
    slept: list[float] = []
    keep.keep(lambda: next(codes), noted.append, slept.append, lambda: 0.0)
    assert noted == [5, 0xC0000005]
    assert slept == [3, 6]


def test_waits_longer_each_time_until_a_long_run() -> None:
    now = [0.0]
    runs = iter([1.0] * 7 + [700.0, 0.0])
    left = [9]
    slept: list[float] = []

    def run() -> int:
        now[0] += next(runs)
        left[0] -= 1
        return 1 if left[0] else 0

    keep.keep(run, lambda _: None, slept.append, lambda: now[0])
    assert slept == [3, 6, 12, 24, 48, 60, 60, 3]
