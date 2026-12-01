"""Pretends to be the ESP32: streams a loud 'speech' burst, checks that reply audio comes back.
Usage: py test_client.py [ws://localhost:8765] [speech.wav (16k mono)]"""
import asyncio, json, sys, wave
import numpy as np
import websockets

async def run(url, wavpath=None):
    if wavpath:
        w = wave.open(wavpath); pcm = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2")
    else:
        t = np.arange(16000 * 2) / 16000
        pcm = (np.sin(2 * np.pi * 220 * t) * 6000 * (1 + np.sin(2 * np.pi * 4 * t)) / 2).astype("<i2")
    quiet = np.random.randint(-60, 60, 16000, dtype=np.int16)
    sig = np.concatenate([quiet, pcm, np.zeros(16000 * 2, dtype=np.int16)])
    got, states = bytearray(), []
    async with websockets.connect(url) as ws:
        async def rx():
            async for m in ws:
                if isinstance(m, bytes): got.extend(m)
                else:
                    states.append(json.loads(m)["state"]); print("state:", m)
        task = asyncio.create_task(rx())
        for i in range(0, len(sig) - 511, 512):
            await ws.send(sig[i:i + 512].tobytes())
            await asyncio.sleep(0.032)
        for _ in range(300):
            await asyncio.sleep(0.1)
            if states[-1:] == ["listening"] and "speaking" in states: break
        task.cancel()
    print("reply audio: %.2f s, states: %s" % (len(got) / 2 / 16000, states))
    with wave.open("reply.wav", "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000); w.writeframes(bytes(got))
    sys.exit(0 if len(got) > 3200 and "thinking" in states else 1)

asyncio.run(run(*(sys.argv[1:3] if len(sys.argv) > 1 else ["ws://localhost:8765"])))
