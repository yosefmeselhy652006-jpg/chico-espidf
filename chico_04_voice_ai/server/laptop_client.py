"""
Chico on the laptop only: laptop mic + laptop speakers + eyes window. No ESP32 needed.
Use it as the fallback demo. Start server.py first (same folder), then run this.
   py laptop_client.py            (eyes window)
   py laptop_client.py --no-gui   (no window, just talk)
"""
import asyncio, json, sys, threading, time, queue
import numpy as np
import websockets

URL = "ws://localhost:8765"
RATE = 16000
BLOCK = 512
GUI = "--no-gui" not in sys.argv
state = {"s": "offline", "t0": time.time()}
mic_q = queue.Queue()
spk_q = queue.Queue()
mute_until = [0.0]


def audio_threads():
    import sounddevice as sd

    def mic_cb(indata, frames, t, status):
        mic_q.put(bytes(indata))
    mic = sd.RawInputStream(samplerate=RATE, channels=1, dtype="int16", blocksize=BLOCK, callback=mic_cb)
    spk = sd.RawOutputStream(samplerate=RATE, channels=1, dtype="int16")
    mic.start(); spk.start()

    def play():
        while True:
            data = spk_q.get()
            spk.write(data)
            mute_until[0] = time.time() + 0.6
    threading.Thread(target=play, daemon=True).start()


async def net():
    while True:
        try:
            async with websockets.connect(URL, max_size=2**20) as ws:
                state["s"] = "listening"
                print("connected")

                async def send_mic():
                    while True:
                        try:
                            d = mic_q.get_nowait()
                        except queue.Empty:
                            await asyncio.sleep(0.01); continue
                        if state["s"] == "listening" and time.time() > mute_until[0] and spk_q.empty():
                            await ws.send(d)
                task = asyncio.create_task(send_mic())
                async for m in ws:
                    if isinstance(m, bytes):
                        spk_q.put(m)
                    else:
                        j = json.loads(m)
                        state["s"] = j["state"]
                        if j.get("text"):
                            print("chico:", j["text"])
                task.cancel()
        except Exception as e:
            state["s"] = "offline"
            print("waiting for server...", type(e).__name__)
            await asyncio.sleep(2)
        state["s"] = "offline"


def run_net():
    asyncio.run(net())


def gui():
    import tkinter as tk, math
    root = tk.Tk(); root.title("Chico"); root.configure(bg="black")
    cv = tk.Canvas(root, width=640, height=320, bg="black", highlightthickness=0); cv.pack()

    def frame():
        cv.delete("all")
        t = time.time() - state["t0"]; s = state["s"]
        blink = (t % 3.2) > 3.0
        h = 40 if blink else 150
        dx = dy = 0; w = 150
        if s == "listening": h = 40 if blink else 170; dy = -8
        if s == "thinking": dx = int(30 * math.sin(t * 3)); dy = -15
        if s == "speaking": h = 150 + int(25 * math.sin(t * 14))
        if s == "offline": h = 14
        for cx in (180, 460):
            cv.create_rectangle(cx - w // 2, 160 - h // 2, cx + w // 2, 160 + h // 2, fill="white", outline="")
            if h > 60:
                cv.create_oval(cx - 35 + dx, 160 - 35 + dy, cx + 35 + dx, 160 + 35 + dy, fill="black")
        cv.create_text(320, 300, text=s, fill="#666", font=("Arial", 14))
        root.after(30, frame)
    frame(); root.mainloop()


if __name__ == "__main__":
    audio_threads()
    threading.Thread(target=run_net, daemon=True).start()
    if GUI:
        gui()
    else:
        while True: time.sleep(1)
