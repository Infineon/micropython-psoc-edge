.. _psoc_edge_quickref:

.. include:: links.rst

Quick reference for the PSOC™ Edge
===================================

.. image:: img/kit-pse84-ai.png
    :alt: KIT_PSE84_AI board
    :width: 540px

The `PSOC™ Edge E84 AI Kit <https://www.infineon.com/evaluation-board/KIT-PSE84-AI>`_.

Below is a quick reference for PSOC™ Edge E84 boards. If it is your first time
working with this port it may be useful to get an overview of the microcontroller:

.. toctree::
   :maxdepth: 1
   :includehidden:

   general.rst
   installation.rst
   mpy-usage.rst

General board control
---------------------

See the :mod:`machine` module for more details.

The :mod:`machine` module::

    import machine

    machine.freq()          # get the current frequency of the Core M33

Pins and GPIO
-------------

See :ref:`machine.Pin <machine.Pin>` for the complete Pin API reference.
This section focuses on the specific PSOC™ Edge port variations and particularities.

The constructor
^^^^^^^^^^^^^^^

The controller pin naming follows the nomenclature ``P<port>_<pin>``, where:

 - ``<port>`` is a numeric identifier for the port (e.g., 0-21 for the PSOC™ Edge E84)
 - ``<pin>`` is the pin number within that port.

Use the respective board pinout diagram to find the available pins and their locations.

This is the ``id`` that needs to be passed to the constructor in one of the following formats:

 - As a **string label**, single or double quoted: ``'P<port>_<pin>'`` or ``"P<port>_<pin>"``
 - A **pre-instantiated object** ``Pin.cpu.<pin>`` or ``Pin.board.<pin>``.

::

    from machine import Pin

    p_in  = Pin('P0_0', Pin.IN)
    p_out = Pin("P7_0", Pin.OUT, value=False)

    p = Pin(Pin.cpu.P17_1, Pin.OPEN_DRAIN)


The pre-instantiated object can be used directly without calling the constructor.
Instead, you can use ``init()`` to configure it.

::

    from machine import Pin

    pin = Pin.cpu.P17_0
    pin.init(mode=Pin.IN)


.. tip::
    Use the REPL interface to discover the available user pins, using tab for completion:

    >>> from machine import Pin
    >>> Pin.cpu.P
    P10_5           P10_7           P11_3           P12_3
    P13_0           P13_1           P13_2           P13_3
    P13_4           P13_5           P13_6           P13_7
    P14_0           P14_1           P14_2           P14_3
    P14_4           P14_5           P14_6           P14_7
    P15_0           P15_1           P15_2           P15_3
    P15_4           P15_5           P15_6           P15_7
    P16_0           P16_1           P16_2           P16_3
    P16_4           P16_5           P16_6           P16_7
    P17_0           P17_1           P17_2           P17_3
    P17_4           P17_5           P17_7           P20_3
    P20_4           P20_5           P20_6           P20_7
    P21_1           P21_2           P21_3           P21_4
    P21_5           P21_6           P21_7           P3_0
    P3_1            P6_4            P6_6            P7_0
    P7_7            P8_0            P8_1            P8_5
    P8_6            P9_0            P9_1            P9_2
    P9_3

    >>> from machine import Pin
    >>> Pin.board.
    AMIC1_CTB_INN   AMIC1_CTB_INP   AMIC1_CTB_OUT   AMIC1_CTB_REF
    AMIC2_CTB_INN   AMIC2_CTB_INP   AMIC2_CTB_OUT   AMIC2_CTB_REF
    I2C_SCL_1V8     I2C_SCL_3V3     I2C_SDA_1V8     I2C_SDA_3V3
    I2S_TX_FYSYNC   I2S_TX_MCK      I2S_TX_SCK      I2S_TX_SD
    I3C_SCL         I3C_SDA         IMU0_INT        IMU1_INT
    MAG_INT         PDM_CLK         PDM_DATA        PRESS_SENS_INT
    RADAR_INT       RADAR_RESET     RADAR_SPI_CLK   RADAR_SPI_CS
    RADAR_SPI_MISO  RADAR_SPI_MOSI  SERIAL_INT0     SERIAL_INT1
    SERIAL_INT2     SERIAL_INT3     USER_BUTTON     USER_LED1
    USER_LED2       USER_LED_B      USER_LED_G      USER_LED_R





The ``drive`` parameter accepts up to 8 levels, which set the following drive strength for the pin:

 - ``DRIVE_0``: 1mA/2mA drive current (normal/high speed IO)
 - ``DRIVE_1``: 2mA/4mA drive current (normal/high speed IO)
 - ``DRIVE_2``: 3mA/6mA drive current (normal/high speed IO)
 - ``DRIVE_3``: 4mA/8mA drive current (normal/high speed IO)
 - ``DRIVE_4``: 5mA/10mA drive current (normal/high speed IO)
 - ``DRIVE_5``: 6mA/12mA drive current (normal/high speed IO)
 - ``DRIVE_6``: 7mA/14mA drive current (normal/high speed IO)
 - ``DRIVE_7``: 8mA/16mA drive current (normal/high speed IO)

For more information about drive strength, check the PSOC™ Edge `Datasheet <pse8x_consumer_datasheet_>`_ and `Architecture Reference Manual <pse8x_arch_ref_manual_>`_.

.. note::

    The following constructor arguments and/or configuration values are NOT supported in this port:

        - ``alt``: Alternate functionality is not supported.
        - ``mode``: ``Pin.ALT``, ``Pin.ALT_OPEN_DRAIN``, and ``Pin.ANALOG`` modes are not supported.
    
    The following ``mode``- ``pull`` combinations are not supported in this port:
    
        - ``Pin.OUT`` with ``Pin.PULL_UP`` or ``Pin.PULL_DOWN``
        - ``Pin.OPEN_DRAIN`` with ``Pin.PULL_DOWN``


Methods
^^^^^^^

.. method:: Pin.irq(handler=None, trigger=(Pin.IRQ_FALLING | Pin.IRQ_RISING), priority=7)

The following parameters have port-specific behavior:

    - ``priority``: Priority values range from 7 (lowest) to 0 (highest). Default is 7.

      .. note::

          All pins on the same port share the same interrupt line. Therefore, only one priority can be set for all pins on the same port. 
          If multiple pins configure interrupts for the same port, the highest priority will be used.
          If only one pin is configured for an interrupt, its priority can be reconfigured to any value.

.. note::

    The following ``irq()`` features are not supported in this port:

        - ``trigger``: The ``Pin.IRQ_LOW_LEVEL`` and ``Pin.IRQ_HIGH_LEVEL`` triggers are not supported.
        - ``wake``: The wake parameter is currently not supported.

.. note::

    When using ``hard=True``, the callback runs directly in ISR context — keep it
    short and allocation-free (no ``print``, no heap allocation).

.. note::

    **None** of the non-core methods from the Pin API are currently implemented for this port.

Signal 
^^^^^^

There's a higher-level abstraction :ref:`machine.Signal <machine.Signal>`
which can be used to invert a pin. Useful for illuminating active-low LEDs
using ``Signal.on()`` or ``Signal.value(1)``.

Bitstream
------------------------------------------------

Use :func:`machine.bitstream` directly for timing-sensitive one-wire protocols::

    import machine

    pin = machine.Pin('P20_5', machine.Pin.OUT)
    # Example timings for 800 kHz class LEDs (T0H, T0L, T1H, T1L) in ns.
    timing = (400, 850, 800, 450)
    data = bytes([0x10, 0x00, 0x00])

    machine.bitstream(pin, 0, timing, data)

.. note::
    Port-specific behavior and limits on PSOC™ Edge:
    
    - Each timing value must be at least 300 ns; smaller values raise ``ValueError``.
    - If the runtime core clock is invalid (0 Hz), transmission raises ``ValueError``.

Memory access
-------------

See :mod:`machine` (``mem8``, ``mem16``, ``mem32``) for the full API.

These objects allow direct read/write access to memory-mapped addresses using
subscript notation::

    from machine import mem8, mem16, mem32

    # Read ARM Cortex-M33 CPUID register (read-only, always safe)
    cpuid = mem32[0xE000ED00]

    # Read SysTick reload value to derive CPU clock
    # reload = 200000 counts at 1 kHz tick -> 200 MHz
    reload = mem32[0xE000E014]

    # Toggle two GPIO pins atomically in a single write
    GPIO_PRT10 = 0x42810500
    OUT_SET    = GPIO_PRT10 + 0x08   # drive HIGH
    OUT_CLR    = GPIO_PRT10 + 0x04   # drive LOW
    mem32[OUT_SET] = (1 << 7) | (1 << 5)  # P10_7 and P10_5 simultaneously

.. note::
    ``mem32`` returns a signed integer. For values with bit 31 set, mask with
    ``0xFFFFFFFF`` to get the unsigned representation::

        value = mem32[addr] & 0xFFFFFFFF

ADC (analog to digital conversion)
----------------------------------

See :ref:`machine.ADC <machine.ADC>` and :ref:`machine.ADCBlock <machine.ADCBlock>`.

On the PSOC™ Edge, a single ADC block with id - ``0`` is available.

Use :class:`ADC` to read analog values from an ADC-capable pin::

    from machine import ADC

    adc = ADC('P15_1')
    print(adc.read_u16())  # raw analog value in the range 0..65535
    print(adc.read_uv())   # analog value in microvolts
    adc.deinit()

This port also supports :class:`ADCBlock` to provide control over ADC configuration.

``ADCBlock.connect()`` accepts a channel, a pin, or both when they resolve to the same ADC source.

Use :class:`ADCBlock` to connect a channel to a pin::

    from machine import ADCBlock

    blk = ADCBlock(0, bits=12)
    adc = blk.connect(1, 'P15_1')
    print(adc.read_u16())
    adc.deinit()

.. note::

    ``ADCBlock(0, bits=12)`` is supported on this port.
    Other ``bits`` values are rejected.

Real time clock (RTC)
---------------------

See :ref:`machine.RTC <machine.RTC>`: ::

    from machine import RTC
    import time

    irq_counter = 0

    def cback(event):
        global irq_counter
        irq_counter += 1

    rtc = RTC()
    rtc.init((2023, 1, 1, 0, 0, 0, 0, 0)) # initialise rtc with specific date and time,
                                          # eg. 2023/1/1 00:00:00
    rtc.datetime((2017, 8, 23, 2, 12, 48, 0, 0)) # set a specific date and
                                                 # time, eg. 2017/8/23 1:12:48
    rtc.datetime() # get date and time

    rtc.irq(trigger=RTC.ALARM0, handler=cback)
    rtc.alarm(1000, repeat=False) # set one-shot short alarm in ms
    rtc.alarm_left() # Read the time left for the alarm to expire
    time.sleep_ms(1008) # wait sufficient time
    print(irq_counter) # Check irq counter

    rtc.irq(trigger=RTC.ALARM0, handler=cback)
    rtc.alarm(3000, repeat=True) # set periodic short alarm in ms
    rtc.cancel() # cancel the alarm

    rtc.irq(trigger=RTC.ALARM0, handler=cback)
    rtc.alarm((2023, 1, 1, 0, 0, 1, 0, 0), repeat=False) # set one-shot longer duration alarm

    rtc.memory(b"hello") # write bytes into RTC user memory
    rtc.memory() # read bytes from RTC user memory


.. note::
    Setting a random week day in 'wday' field is not valid. The underlying library implements the logic to always
    calculate the right weekday based on the year, date and month passed. However, datetime() will not raise an error 
    for this but rather re-write the field with the last calculated actual value.

.. note::
    RTC API behavior on this port has the following specifics:

    - ``RTC()`` is a singleton constructor with no ``id`` or additional constructor arguments.
    - ``rtc.irq()`` accepts alarm trigger ``0`` (``RTC.ALARM0``); ``wake`` is not implemented.
    - ``rtc.alarm()`` accepts ``time`` and optional ``repeat``; no positional alarm ``id`` argument is used.
    - Input ``weekday`` in datetime tuples is ignored and hardware computes the weekday from date fields.
    - The current ``rtc.memory([data])`` maximum payload on KIT_PSE84_AI is 28 bytes.

.. warning::
    RTC alarm timing on this port has second-level resolution. Millisecond alarm values are accepted, but are rounded
    up to whole seconds internally.

Watch dog timer (WDT)
---------------------

See :ref:`machine.WDT <machine.WDT>`: ::

    from machine import WDT

    wdt = WDT(timeout=2000) # initialise wdt with id = 0 (default),
                            # timeout in milliseconds
    wdt.feed() # Feed the WDT. Do this periodically before the timeout.

.. note::
    The minimum timeout is 1 millisecond and the maximum timeout is 383999 milliseconds (~6.4 minutes).

Hardware I2C bus 
----------------

See :ref:`machine.I2C <machine.I2C>` and :ref:`machine.I2CTarget <machine.I2CTarget>` for the complete I2C API reference.

Hardware I2C is available on the PSOC™ Edge E84 using the SCB (Serial Communication Block) 
peripheral. The port supports both controller (master) and target (slave) modes.

.. note::
    External pull-up resistors (typically 4.7kΩ) are required on both SCL and SDA lines.
    Only one I2C instance (controller or target) can be active at a time, as both modes 
    share the same SCB peripheral and pins.


Controller mode (Master)
^^^^^^^^^^^^^^^^^^^^^^^^

Use the ``I2C`` class for controller (master) operations::

    from machine import I2C
    
    i2c = I2C(scl='P17_0', sda='P17_1', freq=100000) 

.. note::
    The nominal Standard-mode (100 KHz) supports the range 48-100 KHz. 
    The nominal Fast-mode (400 KHz) supports the range 244-400 KHz.


Target mode (Slave)
^^^^^^^^^^^^^^^^^^^

Use the ``I2CTarget`` class for target (slave) operations::

    from machine import I2CTarget

    mem = bytearray([0xAA, 0xBB, 0xCC, 0xDD])
    i2c_target = I2CTarget(scl="P17_0", sda="P17_1", addr=0x43, mem=mem)


The I2CTarget implementation on PSOC Edge has the following port-specific details:

**Memory Addressing:**
    - ``addrsize``: 7-bit and 10-bit addresses are accepted.
    - ``mem_addrsize``: ``0`` and ``8`` are supported. The default is ``8``.
    - EEPROM-like internal address phases wider than 8 bits (16/24/32-bit ``mem_addrsize``) are not implemented.


Hardware SPI bus
----------------

See :ref:`machine.SPI <machine.SPI>` for the complete SPI master API reference.
``SPITarget`` is a PSOC™ Edge-specific class and has no separate library page.

Hardware SPI on PSOC™ Edge uses the SCB peripheral and supports both controller
(master) and target (slave) modes.

Controller mode (Master)
^^^^^^^^^^^^^^^^^^^^^^^^

Use the ``SPI`` class for controller-mode transfers::

    from machine import SPI, Pin

    spi = SPI(
        baudrate=1_000_000,
        polarity=0,
        phase=0,
        bits=8,
        firstbit=SPI.MSB,
        sck='P16_0',
        mosi='P16_1',
        miso='P16_2',
    )

    cs = Pin('P16_3', Pin.OUT, value=1)
    tx = b'\x9f\x00\x00\x00'
    rx = bytearray(4)

    cs(0)
    spi.write_readinto(tx, rx)
    cs(1)
    print(rx)

Constructor arguments:

    - ``id``: SCB unit number. Constructing ``SPI`` for an ``id`` already in use
      returns that same object. Can be omitted if the pins are given, in which
      case it is resolved from the pins.
    - ``baudrate``: SPI clock in Hz. Default is ``1_000_000``.
    - ``polarity`` / ``phase``: must be ``0`` or ``1``.
    - ``bits``: only ``8`` is supported.
    - ``firstbit``: ``SPI.MSB`` or ``SPI.LSB``.
    - ``sck``, ``mosi``, ``miso``: SPI signal pins. Pins not given are resolved
      from the ``id``, and pins given must belong to the ``id``.

.. note::

    Chip select (CS/SS) is controlled by user code with ``machine.Pin``.
    It is not driven automatically by ``machine.SPI``.


Target mode (Slave)
^^^^^^^^^^^^^^^^^^^

Use the ``SPITarget`` class for target-mode communication::

    from machine import SPITarget

    spi_t = SPITarget(
        sck='P16_0',
        mosi='P16_1',
        miso='P16_2',
        ssel='P16_3',
        polarity=0,
        phase=0,
        bits=8,
        firstbit=SPITarget.MSB,
    )

    tx = b'\x11\x22\x33\x44'
    rx = bytearray(4)
    spi_t.write_readinto(tx, rx)

    spi_t.deinit()

Constructor arguments:

    - ``id``: SCB unit number, handled as for ``SPI``.
    - ``sck``: SPI clock pin.
    - ``mosi``: target TX pin.
    - ``miso``: target RX pin.
    - ``ssel``: chip-select input pin.
    - ``polarity`` / ``phase``: must be ``0`` or ``1``.
    - ``bits``: only ``8`` is supported.
    - ``firstbit``: ``SPITarget.MSB`` or ``SPITarget.LSB``.

Constants:

    - ``SPITarget.MSB``: most-significant-bit first.
    - ``SPITarget.LSB``: least-significant-bit first.

Methods:

.. method:: SPITarget.init(*, polarity=0, phase=0, bits=8, firstbit=SPITarget.MSB, sck=None, mosi=None, miso=None, ssel=None)

    Reconfigure the SPITarget instance with the constructor arguments except ``id``.
    Arguments not given are reset to their defaults.

.. method:: SPITarget.readinto(buf)

    Read bytes from the SPI target RX FIFO into writable buffer ``buf``.
    Returns the number of bytes read.

    Raises ``OSError`` on timeout.

.. method:: SPITarget.write(buf)

    Write bytes from buffer ``buf`` to the SPI target TX FIFO.
    Returns the number of bytes written.

    Raises ``OSError`` on timeout.

.. method:: SPITarget.write_readinto(tx_buf, rx_buf)

    Full-duplex transfer in target mode. Writes bytes from ``tx_buf`` and
    reads bytes into ``rx_buf``.

    ``tx_buf`` and ``rx_buf`` must have the same length.
    Returns the number of bytes transferred.

    Raises ``ValueError`` if buffer lengths differ.
    Raises ``OSError`` on timeout.

.. method:: SPITarget.deinit()

    Deinitialise the SPITarget instance and release its underlying SCB resource.

The SPITarget implementation on PSOC Edge has the following port-specific details:

- ``bits`` is fixed to 8.
- ``readinto()``, ``write()``, and ``write_readinto()`` are blocking and use an
    internal timeout.
- One ``SPITarget`` instance per SCB unit is supported.



Inter-Processor Communication (IPC)
-------------------------------------

The ``IPC`` class provides message-passing between the two cores using the
hardware IPC pipe peripheral. This is a PSOC™ Edge-specific module — it is not part of
the standard MicroPython ``machine`` API. Currently, for this port, IPC is supported to enable communication from the CM33 core to the CM55 core.
.. note::

    IPC is only available on builds compiled with the ``MULTI_CORE`` flag. The module is
    not present on single-core firmware images. By default it is enabled for this port.

.. note::

    Only CM33 → CM55 communication is currently supported. The CM33 core always acts as
    the initiating side; the CM55 firmware must be built and deployed separately.

The constructor
^^^^^^^^^^^^^^^

::

    from machine import IPC

    ipc = IPC(src_core=IPC.CM33, target_core=IPC.CM55)

Constructor arguments:

    - ``src_core``: Source core ID. Currently only ``IPC.CM33`` (``0``) is supported.
      Default is ``IPC.CM33``.
    - ``target_core``: Destination core ID. Currently only ``IPC.CM55`` (``1``) is supported.
      Default is ``IPC.CM55``.

Up to 5 IPC object instances can be created and this is enforced by the constructor. Each instance can be configured with different source and target cores, but currently only CM33 → CM55 communication is supported regardless of the constructor arguments.

Core ID and command constants
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

The following class-level constants are available on every ``IPC`` object:

    - ``IPC.CM33``: Core ID for the CM33 core (``0``).
    - ``IPC.CM55``: Core ID for the CM55 core (``1``).
    - ``IPC.CMD_START``: Pre-defined start command (``0x82``).
    - ``IPC.CMD_STOP``: Pre-defined stop command (``0x83``).

Methods
^^^^^^^

.. method:: IPC.init()

    Initialise the IPC pipe hardware. Must be called once after construction and before
    any other IPC operation::

        ipc.init()

.. method:: IPC.register_client(client_id, callback, endpoint_id, endpoint_addr)

    Register a client on the source endpoint so that incoming messages addressed
    to ``client_id`` invoke ``callback``.

        - ``client_id``: Unique client identifier (``0``–``7``). Each registered client
          must have a unique ID.
        - ``callback``: A callable invoked as ``callback(client)`` when a message arrives
          for this client. The callback receives a single ``IPCClient`` object with the
          following read-only attributes:

          - ``client.cmd``: Command byte received from the target core.
          - ``client.value``: 32-bit value received from the target core.
          - ``client.id``: The client ID this message was addressed to.

          The callback is deferred and runs in the MicroPython scheduler context (not in
          the ISR), so it is safe to allocate memory and call any MicroPython function.

        - ``endpoint_id``: Endpoint index for source core.
        - ``endpoint_addr``: Endpoint address for the source core.

    Returns ``True`` on success, ``False`` otherwise.

    Maximum of 8 clients can be registered per endpoint. This is a PSOC™ Edge-specific limit.

    Example — registering two independent services::

        def svc1_cb(client):
            print("Service1 received cmd=0x{:02X}".format(client.cmd))

        def svc2_cb(client):
            print("Service2 received cmd=0x{:02X}".format(client.cmd))

        ipc.register_client(3, svc1_cb, 1, 1)   # Service 1
        ipc.register_client(4, svc2_cb, 1, 1)   # Service 2

.. method:: IPC.enable_core(core_id=IPC.CM55)

    Boot the target core and wait for it to start. Currently only ``IPC.CM55`` is
    supported.

        - ``core_id``: The core to enable. Default is ``IPC.CM55``.

    Calling this when the CM55 is already running prints a notice and returns immediately.
    Allow a short delay after this call for CM55 initialisation
    to complete before sending messages::

        ipc.enable_core(IPC.CM55)
        time.sleep(1)   # Wait for CM55 firmware to initialise

.. method:: IPC.send(cmd, value=0, client_id)

    Send a message to a client on the target core.

        - ``cmd``: Command byte. Use ``IPC.CMD_START``, ``IPC.CMD_STOP``, or any
          application-defined value.
        - ``value``: Either a 32-bit integer payload (default ``0``) for a control
          message, or a buffer (``bytes``, ``bytearray`` or ``memoryview``) to stream a
          bulk payload. When a buffer is given the call takes the bulk data path
          described in `Bulk data transfer`_ below, and the ``cmd`` argument is ignored
          (the wire command is always ``IPC.CMD_DATA_AVAIL``).
        - ``client_id``: Client ID on the target core.

    Raises ``OSError`` if the send fails after the maximum number of retries, or if the
    bulk ring stalls while streaming a payload::

        ipc.send(IPC.CMD_START, 0, 5)   # Send CMD_START to CM55 client 5
        ipc.send(IPC.CMD_STOP,  0, 6)   # Send CMD_STOP  to CM55 client 6

.. method:: IPC.is_busy([core_id])

    Check whether the IPC channel for the given core is currently locked.

        - ``core_id``: ``IPC.CM33`` or ``IPC.CM55``

    Returns ``True`` if the channel is busy, ``False`` otherwise::

        if not ipc.is_busy():
            ipc.send(IPC.CMD_START, 0, 5)

        # Check a specific core explicitly
        if ipc.is_busy(IPC.CM55):
            print("CM33 channel is locked")

Complete example
^^^^^^^^^^^^^^^^

The following example demonstrates two independent services sharing a single IPC endpoint,
with each service using its own client IDs on both the CM33 and CM55 sides::

    import time
    from machine import IPC

    ipc = IPC(src_core=IPC.CM33, target_core=IPC.CM55)
    ipc.init()

    # Per-service receive state
    svc1 = {"received": False, "cmd": None}
    svc2 = {"received": False, "cmd": None}

    def svc1_cb(client):
        svc1["received"] = True
        svc1["cmd"] = client.cmd

    def svc2_cb(client):
        svc2["received"] = True
        svc2["cmd"] = client.cmd

    # Register both services on the CM33 endpoint (endpoint_id=1, endpoint_addr=1)
    ipc.register_client(3, svc1_cb, 1, 1)   # Service 1 -- CM33 client_id=3
    ipc.register_client(4, svc2_cb, 1, 1)   # Service 2 -- CM33 client_id=4

    # Boot CM55 and wait for it to initialise
    ipc.enable_core(IPC.CM55)
    time.sleep(1)

    # Send CMD_START to CM55 Service 1 (client_id=5); echo comes back to CM33 client_id=3
    ipc.send(IPC.CMD_START, 0, 5)

    # Send CMD_STOP to CM55 Service 2 (client_id=6); echo comes back to CM33 client_id=4
    ipc.send(IPC.CMD_STOP, 0, 6)

Bulk data transfer
^^^^^^^^^^^^^^^^^^

In addition to fixed ``cmd`` + 32-bit ``value`` control messages, the IPC channel can
stream arbitrary byte buffers between the cores using a pair of lock-free ring buffers
located in the shared ``m33_m55_shared`` memory region. This is useful for passing audio
frames, tensors or any block of data that does not fit in a single control message.

**Sending (CM33 → CM55)**

Pass a buffer (``bytes``, ``bytearray`` or ``memoryview``) as the ``value`` argument of
``IPC.send()``. The data is written to the host→target ring and the total length is
announced to the target ``client_id`` with the ``IPC.CMD_DATA_AVAIL`` doorbell. Payloads
larger than the 64 KB ring are supported: ``IPC.send()`` blocks (with a bounded back-off)
and keeps streaming the remainder as the CM55 drains the ring. The ``cmd`` argument is
ignored on this path (``IPC.CMD_DATA_AVAIL`` is always the wire command)::

    # Bulk transfer: pass a buffer as ``value`` to stream it to CM55 client 5.
    payload = bytes(range(256)) * 40         # 10240 bytes
    ipc.send(IPC.CMD_DATA_AVAIL, payload, 5) # cmd ignored; DATA_AVAIL announces the length

**Receiving (CM55 → CM33)**

When the CM55 firmware sends data back it announces it with ``IPC.CMD_DATA_AVAIL`` to a
CM33 client. Inside that client's callback, branch on the command and drain the
target→host ring with ``client.read()``:

    - ``client.value`` holds the total number of bytes being sent.
    - ``client.read()`` returns up to one ring chunk as a ``memoryview``, or an empty
      ``bytes`` object when no data is available yet. The underlying buffer is reused on
      every call, so copy the bytes out (for example with ``bytearray.extend``) if you
      need to retain them.
    - Loop until ``client.value`` bytes have been read.

Example — send a payload and verify the CM55 echo is received intact (assumes the shipped
CM55 echo firmware, which returns whatever it receives)::

    import time
    from machine import IPC

    ipc = IPC(src_core=IPC.CM33, target_core=IPC.CM55)
    ipc.init()

    rx = {"data": b"", "done": False}

    def svc1_cb(client, state=rx):
        # CM33 client 3 receives both command echoes and the bulk doorbell.
        if client.cmd == IPC.CMD_DATA_AVAIL:
            total = client.value          # bytes CM55 is sending back
            buf = bytearray()
            while len(buf) < total:
                mv = client.read()        # <= one ring chunk
                if len(mv) == 0:          # producer still streaming; wait briefly
                    time.sleep_ms(1)
                    continue
                buf.extend(mv)            # copy out -- the memoryview is reused
            state["data"] = bytes(buf)
            state["done"] = True

    ipc.register_client(3, svc1_cb, 1, 1)    # CM33 client_id=3
    ipc.enable_core(IPC.CM55)
    time.sleep(1)                            # wait for CM55 to initialise

    payload = bytes(range(256)) * 40         # 10240 bytes, larger than one message
    rx["done"] = False
    ipc.send(IPC.CMD_DATA_AVAIL, payload, 5) # buffer -> bulk path, echoed to client 3

    while not rx["done"]:                     # wait for the full echo
        time.sleep_ms(10)

    print("echoed", len(rx["data"]), "bytes, match:", rx["data"] == payload)

.. note::

    Each direction has its own 64 KB ring in the ``m33_m55_shared`` SOCMEM region, shared
    coherently between the two cores, so sending and receiving can proceed concurrently
    (full duplex).

PDM - PCM bus
--------------

PDM/PCM is a asynchronous operation used to connect digital audio devices.
At the physical level, a bus consists of 2 lines: CLK, DATA.

.. warning:: 
    This is not part of the core MicroPython libraries. Therefore, not mapping any existing machine class API and neither supported by other ports.

PDM-PCM objects can be created and initialized using::

    from machine import PDM_PCM

    # On-board microphone (id 3: sck="P8_5", data="P8_6")
    pdm_pcm = PDM_PCM(
        3,
        sample_rate=16000,
        bits=PDM_PCM.BITS_16,
        format=PDM_PCM.STEREO,
        gain=0,
    )

2 modes of operation are supported:
 - blocking
 - non-blocking


Constructor
^^^^^^^^^^^^

.. class:: PDM_PCM([id], *, sck=None, data=None, sample_rate=16000, bits=16, format=MONO, gain=None, ibuf=4000)

   - ``id`` is the PDM channel (``0`` to ``5``). Use the board pinout diagram to find the clock and data pins of each channel.
     Can be omitted if the pins are given, in which case it is resolved from the pins.

   Keyword-only parameters that are supported on this port:

     - ``sck`` is a pin object (or name) for the clock line. If not given, it is resolved from ``id``.
     - ``data`` is a pin object (or name) for the data line. If not given, it is resolved from ``id``.
     - ``sample_rate`` specifies audio sampling rate. **Currently only 16 KHz sample rate is supported**.
     - ``bits`` specifies word length - 16 and 32 being accepted values.
     - ``format`` specifies channel format - STEREO or MONO.
     - ``gain`` is the gain in dB. In case of STEREO format is applies to both channels. The range goes from -103 to +83 dB with 6 dB step. Values will be rounded to the closest step and clipped to the range. Default is 23 dB.
     - ``ibuf`` is the size of the internal ring buffer (in bytes) storing the incoming audio data stream. Default is 4000.

   At least one of ``id`` or the pins must be given. If both are given, the pins must belong to the ``id``,
   otherwise a ``ValueError`` is raised.
   Creating an object with the ``id`` of a live object reconfigures and returns that object.

   .. note::

       In ``STEREO`` format, the ``id`` channel and its pair channel (``id ^ 1``, for example ``3`` and ``2``)
       sample the same clock and data lines, one for each microphone of the stereo pair.
       The pair channel cannot be used by another ``PDM_PCM`` object meanwhile.

Methods
^^^^^^^^

.. method:: PDM_PCM.init(*, sck=None, data=None, sample_rate=16000, bits=16, format=MONO, gain=None, ibuf=4000)
    
    Reconfigures the PDM_PCM object, keeping its ``id``. See the constructor for details on the supported parameters.
    Parameters not given are reset to their default values.
    If the new configuration is not valid, the object keeps its current configuration.

.. method:: PDM_PCM.deinit()

    Deinitializes the PDM_PCM object. Calling it more than once has no effect.
    The object can be initialized again with ``init()``.
    ``readinto()`` and setting the ``gain()`` raise an ``OSError`` while the object is deinitialized.

.. method::  PDM_PCM.readinto(buf)

    Read audio samples into the buffer specified by ``buf``. ``buf`` must support the buffer protocol, such as bytearray or array.
    Sample size can be calculated as (PCM_bits/8) * (format_size); where format_size is 2(stereo mode) and 1(mono mode).
    Returns number of bytes read.

.. method::  PDM_PCM.irq(handler)

    Set the callback.``handler`` is called when ``buf`` becomes full (``readinto`` method).
    Setting a callback changes the ``readinto`` method to non-blocking operation.
    ``handler`` is called in the context of the MicroPython scheduler.

.. method::  PDM_PCM.gain([gain])
    
    Set/get the gain for of all the channels. The gain is specified in dB. The range goes from -103 to +83 dB with 6 dB step. Values will be rounded to the closest step and clipped to the range.
    Default is 23 dB.

Constants
^^^^^^^^^^

.. data:: PDM_PCM.STEREO

   for initialising the PDM_PCM ``format`` to stereo

.. data:: PDM_PCM.MONO

   for initialising the PDM_PCM ``format`` to mono

.. data:: PDM_PCM.BITS_16

   for initialising the PDM_PCM ``bits`` to 16

.. data:: PDM_PCM.BITS_32

   for initialising the PDM_PCM ``bits`` to 32


Display (MIPI DSI)
------------------

The ``psoc_edge.Display`` class drives a MIPI DSI video-mode panel through the
graphics subsystem. It sets up the display controller and the DSI link, and
scans out one of two framebuffers reserved in graphics memory. Panel-specific
setup, such as backlight, panel registers or touch, is left to a Python driver.

.. warning::
    This is not part of the core MicroPython libraries. It is only available
    on boards built with ``MICROPY_PY_PSOC_EDGE_DISPLAY=1`` (KIT_PSE84_AI by
    default). Only RGB565 pixels and video mode without DCS commands are
    supported.

Example for an 800x480 panel on a single DSI lane::

    import framebuf
    import psoc_edge

    disp = psoc_edge.Display(
        800,
        480,
        hsync_front_porch=210,
        hsync_back_porch=20,
        hsync_pulse_width=10,
        vsync_front_porch=20,
        vsync_back_porch=20,
        vsync_pulse_width=5,
        pixel_clock=33_768_000,
        lanes=1,
        lane_rate=810_000_000,
    )
    buf = disp.buffer(1)
    fb = framebuf.FrameBuffer(buf, 800, 480, framebuf.RGB565, disp.stride)
    fb.fill(0x001F)
    disp.show(1)  # page flip at the next vertical sync

Constructor
^^^^^^^^^^^

.. class:: psoc_edge.Display(width, height, *, hsync_front_porch, hsync_back_porch, hsync_pulse_width, vsync_front_porch, vsync_back_porch, vsync_pulse_width, pixel_clock, lanes, lane_rate, stride=None)

   Initialise the display and return the display object. Only one display can
   be active at a time; constructing a second one raises ``OSError(EBUSY)``.
   Both framebuffers are cleared to black and buffer 0 is shown.

     - ``width`` and ``height`` are the visible size in pixels.
     - ``hsync_*`` and ``vsync_*`` are the horizontal (in pixels) and vertical
       (in lines) porches and sync pulse widths of the panel.
     - ``pixel_clock`` is the pixel clock in Hz.
     - ``lanes`` is the number of DSI data lanes, 1 or 2.
     - ``lane_rate`` is the bit rate per DSI lane in bit/s.
     - ``stride`` is the framebuffer line length in pixels. It must be at least
       ``width`` and a multiple of 64, as the display controller reads lines in
       128-byte bursts. Defaults to ``width`` rounded up to a multiple of 64.

   The display controller has no separate memory pitch, so each line sent over
   DSI is ``stride`` pixels long. A panel narrower than the stride shows the
   first ``width`` pixels of each line, and the horizontal timing must be
   valid for a line of ``stride`` pixels.

   A frame of ``stride * height * 2`` bytes must fit into the board's
   framebuffer size, ``MICROPY_HW_DISPLAY_FB_BYTES`` (832 x 480 x 2 bytes on
   KIT_PSE84_AI); larger frames raise ``ValueError``.

Methods
^^^^^^^

.. method:: Display.buffer(index)

   Return a writable ``memoryview`` of framebuffer ``index`` (0 or 1), of
   ``stride * height * 2`` bytes. The memory is statically allocated outside
   the heap and read directly by the display controller.

.. method:: Display.show(index, *, wait=True)

   Scan out framebuffer ``index`` (0 or 1). Nothing is copied: the new address
   takes effect at the next vertical sync. With ``wait=True`` the call returns
   once that frame has started, so the previously shown buffer can be drawn
   into. ``show(None)`` disables the layer and blanks the panel; the next
   ``show(index)`` enables it again.

.. method:: Display.wait_vsync()

   Wait for the start of the next frame.

.. method:: Display.deinit()

   Stop the display controller and the DSI link. Calling it again has no
   effect. The display is also deinitialised on soft reset.

The waiting methods raise ``OSError(ETIMEDOUT)`` if no frame starts within
100 ms, and ``OSError(EIO)`` on a display controller bus error or underflow.
All methods except ``deinit()`` raise ``OSError(ENODEV)`` after the display
has been deinitialised.

Attributes
^^^^^^^^^^

.. attribute:: Display.stride

   The framebuffer line stride, in pixels.

UART
----

See :ref:`machine.UART <machine.UART>`.

The following specialization applies to this port:

Constructor
^^^^^^^^^^^^

.. class:: UART(id)

   The following parameters are supported with limited configuration:
   
   - ``bits``. Only 8 bits.

.. Note::

   These parameters are not implemented:

   - ``txbuf``
   - ``invert`` 


Methods
^^^^^^^

.. method:: UART.init(baudrate=9600, bits=8, parity=None, stop=1, *, ...)

    The same parameters as the constructor are supported, with the same limitations.


PWM
----

Pulse Width Modulation (PWM) signal output on the PSOC™ Edge. See :ref:`machine.PWM <machine.PWM>` for the standard MicroPython PWM API.

.. note::

    Each PWM is driven by a TCPWM0 counter. Its ``id`` (``0`` to ``31``) is the same counter id as for
    ``Timer`` and ``Counter``: 32-bit ids ``0`` to ``7`` and 16-bit ids ``8`` to ``31``. Using an ``id`` whose
    counter is already used by a ``Timer`` or ``Counter`` raises a ``ValueError``.

.. note::

    The base clock driving all counters is **1 MHz** (derived from the 100 MHz PCLK via a shared 16-bit divider). 
    This gives a frequency range of **1 Hz - 500 kHz** and a period resolution of 1 µs.
    For the 16-bit ids ``8`` to ``31`` the minimum frequency is **16 Hz**.

A PWM object can be created and started using::

    from machine import PWM

    pwm = PWM("P16_1", freq=1000, duty_u16=32767)  # 1 kHz, 50 % duty cycle

Constructor
^^^^^^^^^^^^

.. class:: PWM(dest, *, freq, duty_u16, duty_ns, invert=False)

      - ``dest`` — either the ``id`` or the output pin. An integer is a TCPWM0 counter ``id``, not a GPIO number.
        A pin is given as a string label (``"P16_1"``), a ``Pin.cpu.<pin>`` object, or a ``Pin.board.<pin>`` object.

        - With an ``id``, the output pin is the first available output pin of the counter.
        - With a pin, the ``id`` is the first free counter that can drive the pin.

      - ``freq``, ``duty_u16`` and ``duty_ns`` are optional. The output starts once both a frequency and a duty
        are set, from the constructor, ``init()``, ``freq()``, ``duty_u16()`` or ``duty_ns()``.
      - ``duty_ns`` must not exceed the period (``1 000 000 000 / freq`` ns).

    Constructing ``PWM`` for an ``id`` or pin already in use returns that same object, and additional
    arguments reconfigure it. ``init()`` keeps the current value of the arguments not given, and can be
    called again after ``deinit()``.

Complete example
^^^^^^^^^^^^^^^^

::

    from machine import PWM

    # Start a 1 kHz signal at 50 % duty cycle on P16_1 (id 1, the first free counter of P16_1)
    pwm = PWM("P16_1", freq=1000, duty_u16=32767)
    print(pwm)                     # PWM(id=1, pin=P16_1, freq=1000, duty=50.00%)

    # Read back the current settings
    print(pwm.freq())              # 1000
    print(pwm.duty_u16())          # 32767
    print(pwm.duty_ns())           # 500000  (0.5 ms duty cycle at 1 kHz)

    # Update frequency only — duty ratio preserved
    pwm.freq(2000)
    print(pwm.freq())              # 2000

    # Switch to nanosecond duty control: 250 µs duty cycle at 2 kHz = 50 %
    pwm.duty_ns(250000)
    print(pwm.duty_ns())           # 250000

    # Reconfigure; arguments not given keep their current value
    pwm.init(freq=500, duty_u16=16383)   # 500 Hz, 25 %

    # The same output, selected by its id
    pwm = PWM(1)                   # returns the live object above

    # Stop and release the pin
    pwm.deinit()


Timer
-----

Hardware timer using the TCPWM0 peripheral on the PSOC™ Edge. See :ref:`machine.Timer <machine.Timer>` for the standard MicroPython Timer API.

.. note::

    This port provides **32** independent hardware timer instances (IDs ``0`` to ``31``).

    - **32-bit timers**: IDs ``0`` through ``7`` (TCPWM0 counters ``0`` through ``7``).
    - **16-bit timers**: IDs ``8`` through ``31`` (TCPWM0 counters ``256`` through ``279``).

    The TCPWM0 counters are shared with ``Counter`` and ``PWM``. Using a ``Timer`` ``id`` whose
    counter is already used by a ``Counter`` or ``PWM`` raises a ``ValueError``.

.. note::

    The timer clock is **1 MHz** (shared with the system tick). This means:

    - The minimum resolvable period is **1 µs**.
    - With ``period``, the minimum value is **1 ms**.
    - For **32-bit timers** (IDs ``0`` to ``7``), the maximum period is **4 294 967 ms** (~49.7 days).
    - For **16-bit timers** (IDs ``8`` to ``31``), the maximum period is **65 ms**.
    - With ``freq``, the minimum frequency is **1 Hz** and the maximum is **1 000 000 Hz** (1 MHz).
    - Computed period ticks must fit the selected counter width: **1-4 294 967 295** for 32-bit timers, **1-65 535** for 16-bit timers.
    - The ``hard`` parameter is supported. When ``True``, the callback executes in ISR context
      — keep it short and allocation-free (no ``print``, no heap allocation).

Complete example
^^^^^^^^^^^^^^^^

::

    from machine import Timer
    import time

    # --- Periodic soft timer (default) ---
    count = 0

    def on_tick(timer):
        global count
        count += 1
        print("tick", count)

    tim = Timer(0, mode=Timer.PERIODIC, period=500, callback=on_tick)
    time.sleep(3)          # let it fire ~6 times
    tim.deinit()

    # --- One-shot timer ---
    def on_done(timer):
        print("one-shot fired")

    tim = Timer(1, mode=Timer.ONE_SHOT, period=1000, callback=on_done)
    time.sleep(2)
    tim.deinit()

    # --- Frequency-based timer ---
    def on_freq(timer):
        print("2 Hz tick")

    tim = Timer(2, mode=Timer.PERIODIC, freq=2, callback=on_freq)
    time.sleep(3)
    tim.deinit()

    # --- Hard IRQ timer (callback runs in ISR — must be allocation-free) ---
    fired = [False]

    def on_hard(timer):
        fired[0] = True     # list index write is allocation-free

    tim = Timer(0, mode=Timer.ONE_SHOT, period=100, callback=on_hard, hard=True)
    time.sleep_ms(200)
    tim.deinit()
    print("hard fired:", fired[0])

Counter
-------

Hardware edge counter using TCPWM0 on PSOC-Edge. See :ref:`machine.Counter <machine.Counter>` for the common API.

This section lists only PSOC-Edge specifics and deviations.

.. note::

    - IDs ``0`` to ``31`` are available (same TCPWM mapping as ``Timer``: 32-bit IDs ``0-7``, 16-bit IDs ``8-31``).
    - ``src`` must be a pin with ``PERI_TR_IO_INPUT`` routing, and is required by ``init()``.
      ``Counter(id)`` without other arguments only claims the counter: ``value()``, ``cycles()``
      and ``irq()`` raise ``RuntimeError`` until ``init()`` is called.
    - The TCPWM0 counters are shared with ``Timer`` and ``PWM``. Using a ``Counter`` ``id`` whose
      counter is already used by a ``Timer`` or ``PWM`` raises a ``ValueError``.
    - ``min`` must be ``< max``. Both can be negative (e.g., ``min=-100, max=100``).
    - ``match`` is an init-only parameter. It cannot be changed at runtime.
    - ``filter_ns`` is currently not supported.
    - ``match_pin`` is currently not supported.

Complete example
^^^^^^^^^^^^^^^^

::

    # Setup on KIT_PSE84_AI:
    #   P16_7 -> P11_1  (pulse source -> counter src)
    # Optional for index/reset demo:
    #   P16_6 -> P11_3

    from machine import Counter, Pin
    import time

    src = Pin("P11_1")
    pulse_out = Pin("P16_7", Pin.OUT, value=0)

    # Uses edge/direction/max/min/index/reset/match in one init.
    c = Counter(
        0,
        src=src,
        edge=Counter.RISING,
        direction=Counter.UP,
        max=100,
        min=-50,
        index=Pin("P11_3"),
        reset=Pin("P11_3"),
        match=-25,
    )

    # value()/cycles() read-write API.
    print("value:", c.value())
    print("cycles:", c.cycles())
    c.cycles(2)

    irq_events = 0

    def on_counter_irq(_counter):
        global irq_events
        irq_events += 1

    # Subscribe to multiple trigger sources (bitmask).
    irq = c.irq(handler=on_counter_irq,
                trigger=Counter.IRQ_ROLL_OVER | Counter.IRQ_MATCH | Counter.IRQ_INDEX | Counter.IRQ_RESET)

    # Generate a few pulses on src.
    for _ in range(30):
        pulse_out(1)
        time.sleep_us(100)
        pulse_out(0)
        time.sleep_us(100)

    print("value after pulses:", c.value())
    print("cycles after pulses:", c.cycles())
    print("irq flags:", irq.flags())
    print("irq calls:", irq_events)

    c.deinit()

Network Module
--------------

The :mod:`network` module.

See :ref:`network.WLAN <network.WLAN>`:

This section documents only the PSOC™ Edge-specific WLAN behaviour.

.. method:: WLAN.active([is_active])

    Interface activation differs by interface type:

    * STA: ``WLAN.active()`` returns the current connection state. Setting the STA active state is not supported.
    * AP: ``WLAN.active()`` returns whether the access point is running, and ``WLAN.active(True/False)`` starts or stops it.

.. method:: WLAN.scan(ssid=None, bssid=None)

    STA only. Accepts one optional filter per call:

    * ``ssid`` — return only networks matching this SSID.
    * ``bssid`` — return only networks matching this BSSID (bytes of length 6).

    Passing both filters together is not supported.

.. method:: WLAN.connect(ssid, key=None, *, bssid=None)

    Connect the STA interface to an access point.

    * ``ssid`` is required.
    * ``key`` is optional and may be omitted for open networks.
    * ``bssid`` is optional and, if provided, must be 6 bytes.

.. method:: WLAN.isconnected()

    Return the interface connection state:

    * STA: ``True`` when connected to an access point.
    * AP: ``True`` when the access point is running and at least one station is associated.

.. method:: WLAN.status('param')

    .. warning::
        This function does not provide link-up/down connection state. Use
        ``isconnected()`` to check connection status.

    The following query parameters are allowed:

        * ``rssi`` — received signal strength in dBm (STA only).
        * ``stations`` — list of connected station MAC addresses as bytes (AP only).

.. method:: WLAN.config('param')
            WLAN.config(param=value, ...)

    Supported configuration parameters are:

    * AP query parameters:

        - ``channel``
        - ``ssid``
        - ``security``
        - ``key`` / ``password`` — only queryable when the default AP password is set.
        - ``mac``

    * AP set parameters:

        - ``channel``
        - ``ssid``
        - ``security``
        - ``key`` / ``password``

    * STA query parameters:

        - ``channel``
        - ``ssid``
        - ``security``
        - ``mac``

    .. note::
        STA has no settable config parameters. Use ``WLAN.connect(ssid, key)`` to associate to a network.

Constants
^^^^^^^^^

Security mode constants:

.. data:: WLAN.OPEN
        WLAN.WEP
        WLAN.WPA
        WLAN.WPA2
        WLAN.WPA3
        WLAN.WPA2_WPA_PSK
        WLAN.SEC_UNKNOWN

The following helper can be run manually (or placed in ``boot.py``) to connect
to a Wi-Fi network:

::

    def network_connect(ssid, key, timeout_s=30):
        import network
        import time

        wlan = network.WLAN(network.STA_IF)

        if wlan.isconnected():
            print("[Network] Already connected")
            print(wlan.ifconfig())
            return

        wlan.connect(ssid, key)

        for _ in range(timeout_s):
            if wlan.isconnected():
                print("[Network] Connected")
                print(wlan.ifconfig())
                return
            time.sleep(1)

        print("[Network] Connection failed")
