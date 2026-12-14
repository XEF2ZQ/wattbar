# Glossary

Short explanations of the terms used in this project, grouped by topic.

## Power and energy

| Term | Meaning |
|---|---|
| **Discharge rate** | How fast the battery is being emptied, in watts. This is the number wattbar shows |
| **Watt (W), milliwatt (mW)** | Power: energy per second. 1 W = 1000 mW |
| **Joule (J), millijoule (mJ)** | An amount of energy. 1 W during 1 second = 1 J |
| **Watt-hour (Wh)** | A larger amount of energy. A 70 Wh battery can supply 7 W for 10 hours |
| **EMI** | *Energy Meter Interface*: the way Windows programs read the energy counters built into the hardware |
| **RAPL** | *Running Average Power Limit*: energy counters inside the processor. "Package" means the whole chip |
| **EcoQoS** | A setting that tells Windows "this program is never in a hurry". It then prefers efficient cores and low clock speeds |

## How programs wait

| Term | Meaning |
|---|---|
| **Polling** | Asking again and again whether something is new. Simple, but it keeps waking the processor |
| **Event-driven** | Sleeping until the system reports that something happened |
| **Event object** | A switch managed by Windows. One side turns it on, and the other side sleeps until it is on |
| **Asynchronous / overlapped** | Starting a request without waiting for its result. Windows calls this *overlapped I/O* |
| **Thread** | One sequence of instructions being executed. wattbar starts one |
| **Context switch** | The processor stops running one thread and starts another |
| **Timer tick** | One firing of a repeating timer. wattbar's averaging mode uses one per second |
| **Coalescing** | Serving several timers with one wake-up, to save energy |

## Windows programming

| Term | Meaning |
|---|---|
| **Win32 API** | The set of functions that Windows offers to programs, such as `CreateWindowExW` |
| **Handle** | A ticket number for something that belongs to Windows: a window (`HWND`), a file or a device (`HANDLE`) |
| **Driver** | The part of the system that talks to a piece of hardware |
| **IOCTL** | *I/O control*: a numbered command sent to a driver with `DeviceIoControl` |
| **GUID** | A 128-bit number used as a worldwide unique ID, for example for "all battery devices" |
| **Window message** | A small notification that Windows sends to a window, such as `WM_TIMER` |
| **Child window** | A window that lives inside another one and moves and hides with it |
| **Hook** | A function of yours that Windows calls when something happens in another program |
| **Mutex** | An object that only one owner can have. Used here to make sure that only one copy runs |
| **Registry** | The settings database of Windows. Programs listed under its `Run` key start at login |
| **Manifest** | A small XML file inside an `.exe` that tells Windows which features the program supports |
| **Explorer** | The Windows program that shows the desktop, the taskbar and the file windows |
| **Tray** | The area at the end of the taskbar with the small icons and the clock |

## Drawing

| Term | Meaning |
|---|---|
| **GDI** | The classic drawing library of Windows. Used here to draw the text |
| **DWM** | *Desktop Window Manager*: combines all windows into the final picture, using the graphics chip |
| **Compositor** | Another word for what the DWM does |
| **Alpha** | How opaque a pixel is: 0 = invisible, 255 = solid |
| **Premultiplied alpha** | Colours stored already multiplied by their opacity. Makes blending faster, and `UpdateLayeredWindow` needs it |
| **Antialiasing** | Smooth edges: pixels partly covered by a letter get an in-between shade |
| **Layered window** | A window that can be partly transparent |
| **Redraw (repaint)** | Creating the picture of the number again and giving it to Windows |
| **DPI / scaling** | How large things are drawn. 96 DPI is 100 %, 144 DPI is 150 % |

## Building

| Term | Meaning |
|---|---|
| **Compiler** | Translates C code into machine code (`cl.exe`) |
| **Linker** | Combines machine code and libraries into an `.exe` (`link.exe`) |
| **C runtime (CRT)** | The library behind `printf`, `malloc` and `main()`. wattbar works without it |
| **SSE** | Processor instructions that calculate with 4 numbers at once. Tried here, and not worth it |

## Measuring

| Term | Meaning |
|---|---|
| **Noise** | Random changes that have nothing to do with what you test |
| **Control test (A/A test)** | A test where nothing changes. Its result shows how large the noise is |
| **Standard error** | How uncertain an average is. Written after the ±. Smaller is better |
| **Within noise** | The change is too small to tell apart from chance. It does **not** mean "zero" |
| **Median** | The middle value of a sorted list. Less sensitive to outliers than the average |
