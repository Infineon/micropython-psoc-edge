# This test is a sunny-side API check for PDM_PCM.
# It validates expected call flows, not data read correctness.
# No hardware microphone is connected, and no input data read
# validation is performed.
# The functional validation of the PDM_PCM can be done manually
# via the tests/ports/psoc-edge/audio recording utility

from machine import PDM_PCM

print("1. blocking read implementation ")

sck_pin_name = "P9_2"
data_pin_name = "P9_3"
sampling_rates = [16000]
frame_bits = [PDM_PCM.BITS_16, PDM_PCM.BITS_32]
formats = [PDM_PCM.MONO, PDM_PCM.STEREO]

for rate in sampling_rates:
    for format in formats:
        for bits in frame_bits:
            pdm_pcm = PDM_PCM(
                sck=sck_pin_name,
                data=data_pin_name,
                sample_rate=rate,
                bits=bits,
                format=format,
            )

            rx_buf = bytearray([0] * 64)
            num_read = pdm_pcm.readinto(rx_buf)
            print(
                f"data received for format = {format}, bits = {bits}, rate = {rate} : {num_read} bytes read"
            )
            pdm_pcm.deinit()

###############################################################################
print("\n2. sample rates")

import array, gc, math, time
from machine import mem32

PDM0_ROUTE_CTL = 0x44400020  # Bit n set: channel n reads the data pin of channel n ^ 1.


def check(name, f):
    try:
        print(name, ":", f())
    except Exception as e:
        print(name, ":", type(e).__name__, e)


# The PDM test pattern generator feeds channel 4 with a sine, instead of its data pin.
# Its frequency is the PDM clock / (2 * pi * 2^8): 954.9 Hz.
PDM0_TEST_CTL = 0x44400030
SINE_ON_CHANNEL_4 = (1 << 28) | (8 << 20) | (3 << 18) | (3 << 16) | (4 << 8)

pdm_pcm = PDM_PCM(4, sample_rate=48000, gain=83)
print("gain clamped at 48 kHz:", pdm_pcm.gain())
pdm_pcm.deinit()
del pdm_pcm

# Small buffers, as the heap left by the test is fragmented.
levels = []
samples = array.array("h", bytes(512))
for rate in (8000, 16000, 32000, 48000):
    gc.collect()
    pdm_pcm = PDM_PCM(4, sample_rate=rate, gain=-13, ibuf=2560)
    pdm_pcm.readinto(samples)
    num_read, start = 0, time.ticks_ms()
    while time.ticks_diff(time.ticks_ms(), start) < 1000:
        num_read += pdm_pcm.readinto(samples)
    frames_per_sec = num_read / 2 * 1000 / time.ticks_diff(time.ticks_ms(), start)

    mem32[PDM0_TEST_CTL] = SINE_ON_CHANNEL_4
    for _ in range(16):
        pdm_pcm.readinto(samples)
    sum_sq, crossings, num_samples, prev = 0, 0, 0, 0
    for _ in range(4):
        pdm_pcm.readinto(samples)
        for v in samples:
            sum_sq += v * v
            if num_samples and (prev < 0) != (v < 0):
                crossings += 1
            prev = v
            num_samples += 1
    mem32[PDM0_TEST_CTL] = 0
    pdm_pcm.deinit()
    del pdm_pcm

    levels.append(20 * math.log10(math.sqrt(sum_sq / num_samples)))
    tone = crossings * rate / (2 * num_samples)
    expected_tone = 1536000 / (2 * math.pi * 256)
    print(
        f"rate {rate}: frames/s ok: {abs(frames_per_sec - rate) < rate / 100}, "
        f"tone ok: {abs(tone - expected_tone) < expected_tone / 20}"
    )
print("same level for all rates:", max(levels) - min(levels) < 1)
del samples

check("rate not supported", lambda: PDM_PCM(4, sample_rate=44100))
check("ibuf too small", lambda: PDM_PCM(4, ibuf=2048))

###############################################################################
print("\n3. id and pins")

# id 4 is P9_2 (sck) and P9_3 (data)
pdm_pcm = PDM_PCM(4)
print(pdm_pcm)
print("same object for same pins:", PDM_PCM(sck=sck_pin_name, data=data_pin_name) is pdm_pcm)
pdm_pcm.init(format=PDM_PCM.STEREO)
print("init keeps id:", pdm_pcm)
check("invalid init keeps config", lambda: pdm_pcm.init(bits=24))
print("still reading:", pdm_pcm.readinto(rx_buf))
check("id and pins mismatch", lambda: PDM_PCM(3, sck=sck_pin_name, data=data_pin_name))
check("no id and no pins", lambda: PDM_PCM())
check("id out of range", lambda: PDM_PCM(6))
check("id not integer", lambda: PDM_PCM("P9_2"))
check("pin without PDM", lambda: PDM_PCM(sck="P16_0", data=data_pin_name))
pdm_pcm.deinit()
pdm_pcm.deinit()
check("readinto after deinit", lambda: pdm_pcm.readinto(rx_buf))
check("set gain after deinit", lambda: pdm_pcm.gain(0))
pdm_pcm.init()
print("readinto after re-init:", pdm_pcm.readinto(rx_buf))
pdm_pcm.deinit()
# A deinitialized object still owns its buffers until it is collected.
del pdm_pcm

###############################################################################
print("\n4. stereo pair")

pdm_pcm = PDM_PCM(5, format=PDM_PCM.STEREO)
# The route register is only readable while a channel is active.
print("stereo 5 routes channel 4 to data 5:", mem32[PDM0_ROUTE_CTL] & 0xFF == 0x10)
check("pair channel in use", lambda: PDM_PCM(4))
pdm_pcm.deinit()
del pdm_pcm

pdm_pcm = PDM_PCM(4)
print("deinit clears route:", mem32[PDM0_ROUTE_CTL] & 0xFF == 0)
pdm_pcm.deinit()
del pdm_pcm

#############################
print("\n5. Set/Get gain")

pdm_pcm = PDM_PCM(
    sck=sck_pin_name,
    data=data_pin_name,
    sample_rate=16000,
    bits=PDM_PCM.BITS_16,
    format=PDM_PCM.STEREO,
)

pdm_pcm.gain(-50)
print(f"Get gain equal set gain: {pdm_pcm.gain() == -50}")
pdm_pcm.gain(200)
print("Gain clamped to max:", pdm_pcm.gain())
pdm_pcm.gain(-200)
print("Gain clamped to min:", pdm_pcm.gain())
pdm_pcm.deinit()

###############################################################################
print("\n6. irq non-blocking read implementation ")

rx_done = False


def rx_complete_irq(obj):
    global rx_done
    rx_done = True


pdm_pcm = PDM_PCM(
    sck=sck_pin_name,
    data=data_pin_name,
    sample_rate=16000,
    bits=PDM_PCM.BITS_16,
    format=PDM_PCM.STEREO,
)

rx_buf = bytearray([0] * 64)
pdm_pcm.irq(rx_complete_irq)
num_read = pdm_pcm.readinto(rx_buf)

while not rx_done:
    pass

# if we get pass this rx_done flag has been
# modified by the interrupt

print("rx blocking done")

pdm_pcm.deinit()
