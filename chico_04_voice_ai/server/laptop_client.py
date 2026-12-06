"""
Chico on the laptop only: laptop mic + laptop speakers + eyes window. No ESP32 needed.

  py laptop_client.py              (talk into the laptop mic + eyes window)
  py laptop_client.py --no-gui     (talk, no window)
  py laptop_client.py --text       (type instead of talking, replies still come out loud)

Start server.py first (run_server.bat), then this.
"""
import asyncio
import json
import queue
import sys
import threading
import time

import websockets

URL = "ws://localhost:8765"
RATE = 16000
BLOCK = 512
GUI = "--no-gui" not in sys.argv
TEXT = "--text" in sys.argv
state = {"s": "offline", "t0": time.time()}
mic_q = queue.Queue()
spk_q = queue.Queue()
text_q = queue.Queue()
mute_until = [0.0]
stop = threading.Event()


def audio_threads():
    import sounddevice as sd

    def mic_cb(indata, frames, t, status):
        mic_q.put(bytes(indata))

    mic = None
    if not TEXT:
        mic = sd.RawInputStream(samplerate=RATE, channels=1, dtype="int16", blocksize=BLOCK, callback=mic_cb)
        mic.start()
    spk = sd.RawOutputStream(samplerate=RATE, channels=1, dtype="int16")
    spk.start()

    def play():
        while True:
            data = spk_q.get()
            spk.write(data)
            mute_until[0] = time.time() + 0.6
    threading.Thread(target=play, daemon=True).start()


def stdin_thread():
    print("اكتب رسالتك ودوس Enter (اكتب خروج عشان تقفل):", flush=True)
    while not stop.is_set():
        try:
            line = input()
        except (EOFError, KeyboardInterrupt):
            stop.set()
            break
        line = line.strip()
        if line:
            text_q.put(line)


async def net():
    while not stop.is_set():
        try:
            async with websockets.connect(URL, max_size=2**20) as ws:
                state["s"] = "listening"
                print("متوصل بالسيرفر", flush=True)

                async def send_mic():
                    while True:
                        try:
                            d = mic_q.get_nowait()
                        except queue.Empty:
                            await asyncio.sleep(0.01)
                            continue
                        if state["s"] == "listening" and time.time() > mute_until[0] and spk_q.empty():
                            await ws.send(d)

                async def send_text():
                    while True:
                        try:
                            t = text_q.get_nowait()
                        except queue.Empty:
                            await asyncio.sleep(0.05)
                            continue
                        if t in ("خروج", "exit", "quit"):
                            stop.set()
                            return
                        await ws.send(json.dumps({"type": "text", "text": t}, ensure_ascii=False))

                tasks = [asyncio.create_task(send_text() if TEXT else send_mic())]
                async for m in ws:
                    if isinstance(m, bytes):
                        spk_q.put(m)
                    else:
                        j = json.loads(m)
                        state["s"] = j["state"]
                        if j.get("text"):
                            print("شيكو:", j["text"], flush=True)
                        if j.get("error"):
                            print("(خطأ من السيرفر:", j["error"], ")", flush=True)
                for t in tasks:
                    t.cancel()
        except Exception as e:
            state["s"] = "offline"
            print("مستني السيرفر... شغّل run_server.bat الأول.", type(e).__name__, flush=True)
            await asyncio.sleep(2)
        state["s"] = "offline"


def gui():
    import tkinter as tk
    import math
    root = tk.Tk()
    root.title("Chico")
    root.configure(bg="black")
    cv = tk.Canvas(root, width=640, height=320, bg="black", highlightthickness=0)
    cv.pack()

    def frame():
        cv.delete("all")
        t = time.time() - state["t0"]
        s = state["s"]
        blink = (t % 3.2) > 3.0
        h = 40 if blink else 150
        dx = dy = 0
        w = 150
        if s == "listening":
            h = 40 if blink else 170
            dy = -8
        if s == "thinking":
            dx = int(30 * math.sin(t * 3))
            dy = -15
        if s == "speaking":
            h = 150 + int(25 * math.sin(t * 14))
        if s == "offline":
            h = 14
        for cx in (180, 460):
            cv.create_rectangle(cx - w // 2, 160 - h // 2, cx + w // 2, 160 + h // 2, fill="white", outline="")
            if h > 60:
                cv.create_oval(cx - 35 + dx, 160 - 35 + dy, cx + 35 + dx, 160 + 35 + dy, fill="black")
        cv.create_text(320, 300, text=s, fill="#666", font=("Arial", 14))
        root.after(30, frame)

    frame()
    root.mainloop()
    stop.set()


if __name__ == "__main__":
    audio_threads()
    if TEXT:
        threading.Thread(target=stdin_thread, daemon=True).start()
    threading.Thread(target=lambda: asyncio.run(net()), daemon=True).start()
    if GUI:
        gui()
    else:
        while not stop.is_set():
            time.sleep(0.3)
