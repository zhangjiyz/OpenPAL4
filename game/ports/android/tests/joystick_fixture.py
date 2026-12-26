"""Print a uinput recording for Android emulator joystick regression #196."""
import argparse
import json


def recording(dual):
    # Linux ABS_X/Y, optional ABS_Z/RZ, ABS_GAS/BRAKE (Android R/L triggers).
    axes = [0, 1] + ([2, 5] if dual else []) + [9, 10]
    yield dict(command="register", name="PAL4 QA Pad", vid=60400, pid=60400, bus="usb",
               configuration=[dict(type=100, data=[1, 3]),
                              dict(type=101, data=[304, 305, 307, 308, 310, 311, 315]),
                              dict(type=103, data=axes)],
               abs_info=[dict(code=code, info=dict(minimum=0 if code >= 9 else -32767,
                  maximum=32767, flat=100, fuzz=0, resolution=0)) for code in axes])

    def move(*events):
        return dict(command="inject", events=[*events, 0, 0, 0])

    yield dict(command="delay", duration=1800)
    yield move(3, 0, 1100, 3, 1, 600)
    yield dict(command="delay", duration=1200)
    yield move(3, 0, 23000, 3, 1, 300, 3, 9, 1, 3, 10, 1)
    yield dict(command="delay", duration=1250)
    yield move(3, 0, 0, 3, 1, 0, 3, 9, 0, 3, 10, 0)
    yield dict(command="delay", duration=500)
    if dual:
        yield move(3, 5, 31000)
    yield dict(command="delay", duration=3000)
    yield move(3, 0, 5)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dual", action="store_true")
    parser.add_argument("--idle", action="store_true", help="register a passive controller for 17 seconds")
    args = parser.parse_args()
    if args.idle:
        print(json.dumps(dict(next(recording(False)), id=1, name="Idle Input", pid=60399)))
        print(json.dumps(dict(id=1, command="delay", duration=17000)))
    else:
        for event in recording(args.dual):
            print(json.dumps(dict(id=1, **event)))
