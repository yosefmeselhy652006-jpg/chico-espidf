"""
Chico voice server.
ESP32 --(WebSocket, PCM16 16kHz mono)--> VAD -> speech-to-text -> AI -> text-to-speech --> ESP32

Protocol
  ESP32 -> server : binary frames, PCM16 little-endian, 16 kHz, mono (mic)
  server -> ESP32 : text   {"state": "thinking" | "speaking" | "listening", ...}
                    binary PCM16 16 kHz mono (reply audio)
Run:  py server.py        (MOCK=1 py server.py  -> test without any API key)
Providers: Gemini (free tier, default when GEMINI_API_KEY is set) or OpenAI (OPENAI_API_KEY).
"""
import asyncio
import json
import os
import sys
import time
import wave
import io
import logging
from pathlib import Path

import numpy as np
import websockets

HERE = Path(__file__).parent
RATE = 16000
FRAME_BYTES = 1024            # 512 samples = 32 ms (what the firmware sends)
PORT = int(os.environ.get("PORT", "8765"))

STT_MODEL = os.environ.get("STT_MODEL", "gpt-4o-mini-transcribe")
LLM_MODEL = os.environ.get("LLM_MODEL", "gpt-4o-mini")
TTS_MODEL = os.environ.get("TTS_MODEL", "gpt-4o-mini-tts")
TTS_VOICE = os.environ.get("TTS_VOICE", "nova")

SYSTEM_PROMPT = os.environ.get("CHICO_PROMPT") or (
    "You are Chico (شيكو), a small friendly desk robot with expressive eyes. "
    "Reply in the same language the user speaks. If they speak Arabic, use warm, simple Egyptian Arabic. "
    "Keep answers short: one to three sentences, because they are spoken aloud. "
    "No lists, no markdown, no emojis."
)

# --- VAD settings (energy based, adapts to room noise) ---
MIN_THRESHOLD = 350           # RMS floor
NOISE_MULT = 3.0
START_FRAMES = 3              # consecutive loud frames to start
END_SILENCE_S = 0.8           # silence that ends an utterance
MIN_SPEECH_S = 0.4
MAX_SPEECH_S = 15.0
PREROLL_FRAMES = 6

log = logging.getLogger("chico")


def load_env():
    f = HERE / ".env"
    if f.exists():
        for line in f.read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if line and not line.startswith("#") and "=" in line:
                k, v = line.split("=", 1)
                os.environ.setdefault(k.strip(), v.strip().strip('"').strip("'"))


MOCK = os.environ.get("MOCK") == "1"


def pcm_to_wav(pcm: bytes) -> bytes:
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(pcm)
    return buf.getvalue()


def resample_24k_to_16k(samples: np.ndarray) -> np.ndarray:
    """samples length must be a multiple of 3. 3 in -> 2 out (linear)."""
    n = len(samples)
    if n == 0:
        return samples
    out_n = n * 2 // 3
    pos = np.arange(out_n) * 1.5
    return np.interp(pos, np.arange(n), samples.astype(np.float32)).astype(np.int16)


# ----------------------------- providers -----------------------------
class OpenAIBackend:
    def __init__(self):
        from openai import AsyncOpenAI
        if not os.environ.get("OPENAI_API_KEY"):
            sys.exit("OPENAI_API_KEY is missing. Put it in server/.env (see .env.example).")
        self.client = AsyncOpenAI()

    async def stt(self, pcm: bytes) -> str:
        r = await self.client.audio.transcriptions.create(
            model=STT_MODEL, file=("speech.wav", pcm_to_wav(pcm), "audio/wav"))
        return (r.text or "").strip()

    async def chat(self, history: list) -> str:
        r = await self.client.chat.completions.create(
            model=LLM_MODEL,
            messages=[{"role": "system", "content": SYSTEM_PROMPT}] + history,
            max_tokens=200)
        return (r.choices[0].message.content or "").strip()

    async def tts(self, text: str):
        """async generator of PCM16 16 kHz chunks"""
        carry = np.zeros(0, dtype=np.int16)
        leftover = b""
        async with self.client.audio.speech.with_streaming_response.create(
                model=TTS_MODEL, voice=TTS_VOICE, input=text, response_format="pcm") as resp:
            async for chunk in resp.iter_bytes(4800):
                data = leftover + chunk
                if len(data) % 2:
                    leftover, data = data[-1:], data[:-1]
                else:
                    leftover = b""
                s = np.concatenate([carry, np.frombuffer(data, dtype="<i2")])
                usable = len(s) // 3 * 3
                carry = s[usable:]
                out = resample_24k_to_16k(s[:usable])
                if len(out):
                    yield out.astype("<i2").tobytes()


class GeminiBackend:
    """Google Gemini API (free tier). Interactions API via the google-genai SDK."""
    STT = os.environ.get("GEMINI_STT_MODEL", "gemini-3.5-flash-lite")
    LLM = os.environ.get("GEMINI_LLM_MODEL", "gemini-3.5-flash-lite")
    TTS = os.environ.get("GEMINI_TTS_MODEL", "gemini-3.8-flash-lite-tts")
    VOICE = os.environ.get("GEMINI_VOICE", "Kore")

    def __init__(self):
        from google import genai
        key = os.environ.get("GEMINI_API_KEY")
        if not key:
            sys.exit("GEMINI_API_KEY is missing. Put it in server/.env (see .env.example).")
        self.client = genai.Client(api_key=key, http_options={"api_version": "v1beta"})

    async def stt(self, pcm: bytes) -> str:
        import base64
        r = await self.client.aio.interactions.create(
            model=self.STT, store=False,
            input=[
                {"type": "text", "text": "Transcribe this speech exactly, in the language spoken "
                 "(Arabic stays Arabic, Egyptian dialect is fine). Output only the transcript. "
                 "If there is no clear speech, output nothing."},
                {"type": "audio", "data": base64.b64encode(pcm_to_wav(pcm)).decode(), "mime_type": "audio/wav"},
            ])
        return (r.output_text or "").strip()

    async def chat(self, history: list) -> str:
        convo = "\n".join(("User: " if m["role"] == "user" else "Chico: ") + m["content"] for m in history)
        r = await self.client.aio.interactions.create(
            model=self.LLM, store=False, system_instruction=SYSTEM_PROMPT,
            input=convo + "\nChico:")
        return (r.output_text or "").strip()

    async def tts(self, text: str):
        import base64
        r = await self.client.aio.interactions.create(
            model=self.TTS, store=False,
            input=[{"type": "user_input", "content": [{"type": "text", "text": text}]}],
            response_format={"type": "audio", "mime_type": "audio/l16", "sample_rate": 16000},
            generation_config={"speech_config": [{"voice": self.VOICE}]})
        data = base64.b64decode(r.output_audio.data)
        if data[:4] == b"RIFF":              # safety: a WAV came back instead of raw PCM
            with wave.open(io.BytesIO(data)) as w:
                rate = w.getframerate()
                data = w.readframes(w.getnframes())
            if rate == 24000:
                s = np.frombuffer(data[: len(data) // 6 * 6], dtype="<i2")
                data = resample_24k_to_16k(s).astype("<i2").tobytes()
        for i in range(0, len(data), 8192):
            yield data[i:i + 8192]


class MockBackend:
    """No API key needed: proves the whole audio path end to end."""
    async def stt(self, pcm):
        return "mock: heard %.1f seconds" % (len(pcm) / 2 / RATE)

    async def chat(self, history):
        return "This is a mock reply."

    async def tts(self, text):
        t = np.arange(int(RATE * 1.2)) / RATE
        tone = (np.sin(2 * np.pi * 440 * t) * 8000 * np.minimum(1, np.minimum(t, 1.2 - t) * 20)).astype("<i2")
        for i in range(0, len(tone), 2048):
            yield tone[i:i + 2048].tobytes()


# ----------------------------- session -----------------------------
class Session:
    def __init__(self, ws, backend):
        self.ws = ws
        self.backend = backend
        self.history = []
        self.busy = False
        self.noise = 150.0
        self.reset_vad()

    def reset_vad(self):
        self.preroll = []
        self.speech = []
        self.loud = 0
        self.quiet = 0
        self.in_speech = False

    async def send_state(self, state, **kw):
        await self.ws.send(json.dumps({"state": state, **kw}, ensure_ascii=False))

    async def on_audio(self, frame: bytes):
        if self.busy:
            return
        s = np.frombuffer(frame, dtype="<i2")
        if len(s) == 0:
            return
        rms = float(np.sqrt(np.mean(s.astype(np.float32) ** 2)))
        thr = max(MIN_THRESHOLD, self.noise * NOISE_MULT)
        loud = rms > thr
        if not self.in_speech:
            if not loud:
                self.noise = 0.95 * self.noise + 0.05 * rms
            self.preroll.append(frame)
            self.preroll = self.preroll[-PREROLL_FRAMES:]
            self.loud = self.loud + 1 if loud else 0
            if self.loud >= START_FRAMES:
                self.in_speech = True
                self.speech = list(self.preroll)
                self.quiet = 0
                log.info("speech start (rms %.0f thr %.0f)", rms, thr)
            return
        self.speech.append(frame)
        self.quiet = 0 if loud else self.quiet + 1
        dur = len(self.speech) * FRAME_BYTES / 2 / RATE
        if self.quiet * FRAME_BYTES / 2 / RATE >= END_SILENCE_S or dur >= MAX_SPEECH_S:
            pcm = b"".join(self.speech)
            self.reset_vad()
            if dur - END_SILENCE_S < MIN_SPEECH_S:
                return
            self.busy = True
            asyncio.create_task(self.respond(pcm))

    async def respond(self, pcm: bytes):
        try:
            await self.send_state("thinking")
            t0 = time.time()
            text = await self.backend.stt(pcm)
            log.info("you: %s  (stt %.1fs)", text, time.time() - t0)
            if not text:
                return
            self.history.append({"role": "user", "content": text})
            self.history = self.history[-12:]
            reply = await self.backend.chat(self.history)
            log.info("chico: %s  (+%.1fs)", reply, time.time() - t0)
            self.history.append({"role": "assistant", "content": reply})
            await self.send_state("speaking", text=reply)
            first = True
            async for chunk in self.backend.tts(reply):
                if first:
                    log.info("first audio after %.1fs", time.time() - t0)
                    first = False
                for i in range(0, len(chunk), 4096):
                    await self.ws.send(chunk[i:i + 4096])
        except websockets.ConnectionClosed:
            return
        except Exception as e:  # keep the robot alive whatever the API does
            log.error("pipeline error: %s: %s", type(e).__name__, e)
        finally:
            self.busy = False
            self.reset_vad()
            try:
                await self.send_state("listening")
            except Exception:
                pass


async def handler(ws, backend):
    log.info("client connected: %s", getattr(ws, "remote_address", "?"))
    sess = Session(ws, backend)
    try:
        await sess.send_state("listening")
        async for msg in ws:
            if isinstance(msg, (bytes, bytearray)):
                await sess.on_audio(bytes(msg))
    except websockets.ConnectionClosed:
        pass
    finally:
        log.info("client disconnected")


async def main():
    load_env()
    if os.environ.get("MOCK") == "1":
        backend, name = MockBackend(), "MOCK"
    elif os.environ.get("PROVIDER", "").lower() == "openai" or (
            not os.environ.get("GEMINI_API_KEY") and os.environ.get("OPENAI_API_KEY")):
        backend, name = OpenAIBackend(), "OpenAI"
    else:
        backend, name = GeminiBackend(), "Gemini"
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s", datefmt="%H:%M:%S")
    async with websockets.serve(lambda ws: handler(ws, backend), "0.0.0.0", PORT, max_size=2**20):
        log.info("Chico server listening on ws://0.0.0.0:%d  (%s)", PORT, name)
        await asyncio.Future()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
