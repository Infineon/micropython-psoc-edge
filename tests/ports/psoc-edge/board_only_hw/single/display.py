# Test psoc_edge.Display. A panel does not need to be connected: the display
# controller generates frames on its own.
import psoc_edge

try:
    psoc_edge.Display
except AttributeError:
    print("SKIP")
    raise SystemExit

TIMING = {
    "hsync_front_porch": 210,
    "hsync_back_porch": 20,
    "hsync_pulse_width": 10,
    "vsync_front_porch": 20,
    "vsync_back_porch": 20,
    "vsync_pulse_width": 5,
    "pixel_clock": 33_768_000,
    "lanes": 1,
    "lane_rate": 810_000_000,
}


def check_error(exc, *args, **kwargs):
    try:
        psoc_edge.Display(*args, **kwargs)
    except exc as e:
        if exc is OSError:
            print("OSError", e.errno)
        else:
            print("ValueError")


# Argument validation.
check_error(ValueError, 0, 480, **TIMING)
check_error(ValueError, 800, 480, stride=700, **TIMING)
check_error(ValueError, 800, 480, stride=850, **TIMING)
check_error(ValueError, 832, 512, **TIMING)
check_error(ValueError, 800, 480, format=1, **TIMING)
timing = dict(TIMING)
timing["lanes"] = 3
check_error(ValueError, 800, 480, **timing)
timing = dict(TIMING)
timing["lane_rate"] = 2_600_000_000
check_error(ValueError, 800, 480, **timing)
timing["lane_rate"] = -1
check_error(ValueError, 800, 480, **timing)

disp = psoc_edge.Display(800, 480, **TIMING)
print(disp)
print(disp.width, disp.height, disp.stride)
check_error(OSError, 800, 480, **TIMING)

# Buffers are separate and cleared on init.
b0 = disp.buffer(0)
b1 = disp.buffer(1)
print(len(b0), len(b1), b0[0], b1[-1])
try:
    disp.buffer(2)
except ValueError:
    print("ValueError")
b1[0] = 0x5A
print(b0[0], b1[0])

# Page flipping and blanking.
disp.show(b1)
disp.show(b0, wait=False)
disp.wait_vsync()
disp.show(None)
disp.show(b1)
for buf in (bytearray(16), b1[64:]):
    try:
        disp.show(buf)
    except ValueError:
        print("ValueError")

# Deinit is idempotent and frees the singleton.
disp.deinit()
disp.deinit()
print(disp)
for f in (disp.wait_vsync, lambda: disp.show(b0), lambda: disp.buffer(0)):
    try:
        f()
    except OSError as e:
        print("OSError", e.errno)

disp = psoc_edge.Display(640, 480, stride=704, **TIMING)
print(disp, len(disp.buffer(0)), disp.buffer(1)[0])
disp.show(disp.buffer(1))
disp.deinit()
