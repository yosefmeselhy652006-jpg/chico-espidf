"""
Chico voice server.
ESP32 / laptop --(WebSocket, PCM16 16kHz mono)--> VAD -> speech-to-text -> AI -> text-to-speech --> audio back

Protocol
  client -> server : binary frames, PCM16 little-endian, 16 kHz, mono (mic)
                     or text frame  {"type": "text", "text": "..."}   (typing instead of talking)
  server -> client : text   {"state": "listening" | "thinking" | "speaking", "text": "..."}
                     binary PCM16 16 kHz mono (reply audio)

Run:  py server.py          (needs GEMINI_API_KEY in server/.env -- run setup.bat first)
      set MOCK=1 && py server.py     (no key at all, for testing the audio path)
"""
import asyncio
import base64
import io
import json
import logging
import os
import sys
import time
import urllib.error
import urllib.request
import wave
from pathlib import Path

import numpy as np
import websockets

HERE = Path(__file__).parent
RATE = 16000
FRAME_BYTES = 1024            # 512 samples = 32 ms (what the firmware sends)
PORT = int(os.environ.get("PORT", "8765"))

GEMINI_BASE = os.environ.get("GEMINI_BASE_URL", "https://generativelanguage.googleapis.com").rstrip("/")

SYSTEM_PROMPT = os.environ.get("CHICO_PROMPT") or (
    "You are Chico (شيكو), a small friendly desk robot with expressive eyes. "
    "Reply in the same language the user speaks. If they speak Arabic, use warm, simple Egyptian Arabic. "
    "Keep answers short: one to three sentences, because they are spoken aloud. "
    "No lists, no markdown, no emojis."
)

STT_PROMPT = (
    "Transcribe this speech exactly, in the language spoken (Arabic stays Arabic, Egyptian dialect is fine). "
    "Output only the transcript. If there is no clear speech, output nothing."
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


def resample(samples: np.ndarray, src: int, dst: int) -> np.ndarray:
    if src == dst or len(samples) == 0:
        return samples.astype(np.int16)
    out_n = int(round(len(samples) * dst / src))
    pos = np.arange(out_n) * (src / dst)
    return np.interp(pos, np.arange(len(samples)), samples.astype(np.float32)).astype(np.int16)


def _http_post_json(url: str, api_key: str, payload: dict, timeout: float = 60.0) -> dict:
    """Blocking POST. Raises RuntimeError with the API's own message on failure."""
    body = json.dumps(payload).encode("utf-8")
    req = urllib.request.Request(url, data=body, method="POST", headers={
        "Content-Type": "application/json",
        "x-goog-api-key": api_key,
    })
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        raw = e.read().decode("utf-8", "replace")
        msg = raw
        try:
            j = json.loads(raw)
            msg = (j.get("error") or {}).get("message") or raw
        except Exception:
            pass
        raise RuntimeError("HTTP %d: %s" % (e.code, msg[:400])) from None
    except urllib.error.URLError as e:
        raise RuntimeError("network: %s" % e.reason) from None


def _text_of(interaction: dict) -> str:
    out = []
    for step in interaction.get("steps") or []:
        if step.get("type") != "model_output":
            continue
        for c in step.get("content") or []:
            if c.get("type") == "text" and c.get("text"):
                out.append(c["text"])
    return "".join(out)


def _audio_of(interaction: dict):
    """Return (pcm_bytes, sample_rate). Handles raw L16 and WAV replies."""
    for step in interaction.get("steps") or []:
        for c in step.get("content") or []:
            if c.get("type") != "audio" or not c.get("data"):
                continue
            raw = base64.b64decode(c["data"])
            rate = int(c.get("sample_rate") or 0)
            if raw[:4] == b"RIFF":
                with wave.open(io.BytesIO(raw)) as w:
                    rate = w.getframerate()
                    raw = w.readframes(w.getnframes())
            return raw, rate or 24000
    return b"", 0


# ----------------------------- providers -----------------------------
class GeminiBackend:
    """Google Gemini over the plain REST Interactions API (no SDK needed)."""

    def __init__(self):
        self.key = os.environ.get("GEMINI_API_KEY", "").strip()
        if not self.key:
            sys.exit("GEMINI_API_KEY is missing. Run setup.bat in this folder first.")
        self.url = GEMINI_BASE + "/v1beta/interactions"
        self.stt_models = [m for m in [os.environ.get("GEMINI_STT_MODEL", "gemini-3.5-transcribe"),
                                       "gemini-3.5-flash-lite"] if m]
        self.llm_model = os.environ.get("GEMINI_LLM_MODEL", "gemini-3.5-flash-lite")
        self.tts_model = os.environ.get("GEMINI_TTS_MODEL", "gemini-3.8-flash-lite-tts")
        self.voice = os.environ.get("GEMINI_VOICE", "Kore")

    async def _create(self, payload: dict) -> dict:
        last = None
        for attempt in (0, 1):
            try:
                return await asyncio.to_thread(_http_post_json, self.url, self.key, payload)
            except RuntimeError as e:
                last = e
                text = str(e)
                transient = ("HTTP 429" in text) or ("HTTP 500" in text) or ("HTTP 503" in text)
                if attempt == 0 and transient:
                    log.warning("retrying after %s", text)
                    await asyncio.sleep(1.5)
                    continue
                raise
        raise last  # pragma: no cover

    async def stt(self, pcm: bytes) -> str:
        part = {"type": "audio", "data": base64.b64encode(pcm_to_wav(pcm)).decode(), "mime_type": "audio/wav"}
        for i, model in enumerate(self.stt_models):
            try:
                r = await self._create({"model": model, "store": False,
                                        "input": [{"type": "text", "text": STT_PROMPT}, part]})
            except RuntimeError as e:
                # a model that does not exist / is not allowed -> try the next one once
                if i + 1 < len(self.stt_models):
                    log.warning("stt model %s failed (%s), falling back", model, e)
                    continue
                raise
            if i > 0:
                self.stt_models = [model]
            return _text_of(r).strip()
        return ""

    async def chat(self, history: list) -> str:
        convo = "\n".join(("User: " if m["role"] == "user" else "Chico: ") + m["content"] for m in history)
        r = await self._create({"model": self.llm_model, "store": False,
                                "system_instruction": SYSTEM_PROMPT,
                                "input": convo + "\nChico:"})
        return _text_of(r).strip()

    async def tts(self, text: str):
        r = await self._create({
            "model": self.tts_model,
            "store": False,
            "input": [{"type": "user_input", "content": [{"type": "text", "text": text}]}],
            "response_format": {"type": "audio", "mime_type": "audio/l16", "sample_rate": RATE},
            "generation_config": {"speech_config": [{"voice": self.voice}]},
        })
        pcm, rate = _audio_of(r)
        if not pcm:
            raise RuntimeError("the TTS model returned no audio")
        if rate != RATE:
            pcm = resample(np.frombuffer(pcm, dtype="<i2"), rate, RATE).astype("<i2").tobytes()
        for i in range(0, len(pcm), 8192):
            yield pcm[i:i + 8192]


class OpenAIBackend:
    """Optional. Needs `pip install openai` and OPENAI_API_KEY."""

    STT_MODEL = os.environ.get("STT_MODEL", "gpt-4o-mini-transcribe")
    LLM_MODEL = os.environ.get("LLM_MODEL", "gpt-4o-mini")
    TTS_MODEL = os.environ.get("TTS_MODEL", "gpt-4o-mini-tts")
    TTS_VOICE = os.environ.get("TTS_VOICE", "nova")

    def __init__(self):
        from openai import AsyncOpenAI
        if not os.environ.get("OPENAI_API_KEY"):
            sys.exit("OPENAI_API_KEY is missing. Put it in server/.env.")
        self.client = AsyncOpenAI()

    async def stt(self, pcm: bytes) -> str:
        r = await self.client.audio.transcriptions.create(
            model=self.STT_MODEL, file=("speech.wav", pcm_to_wav(pcm), "audio/wav"))
        return (r.text or "").strip()

    async def chat(self, history: list) -> str:
        r = await self.client.chat.completions.create(
            model=self.LLM_MODEL,
            messages=[{"role": "system", "content": SYSTEM_PROMPT}] + history,
            max_tokens=200)
        return (r.choices[0].message.content or "").strip()

    async def tts(self, text: str):
        carry = np.zeros(0, dtype=np.int16)
        leftover = b""
        async with self.client.audio.speech.with_streaming_response.create(
                model=self.TTS_MODEL, voice=self.TTS_VOICE, input=text, response_format="pcm") as resp:
            async for chunk in resp.iter_bytes(4800):
                data = leftover + chunk
                if len(data) % 2:
                    leftover, data = data[-1:], data[:-1]
                else:
                    leftover = b""
                s = np.concatenate([carry, np.frombuffer(data, dtype="<i2")])
                usable = len(s) // 3 * 3
                carry = s[usable:]
                out = resample(s[:usable], 24000, RATE)
                if len(out):
                    yield out.astype("<i2").tobytes()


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
            asyncio.create_task(self.respond(pcm=pcm))

    async def on_text(self, raw: str):
        """Typing instead of talking: {"type": "text", "text": "..."}"""
        try:
            msg = json.loads(raw)
        except Exception:
            return
        text = (msg.get("text") or "").strip()
        if not text or self.busy:
            return
        self.busy = True
        asyncio.create_task(self.respond(text=text))

    async def respond(self, pcm=None, text=None):
        try:
            await self.send_state("thinking")
            t0 = time.time()
            if text is None:
                text = await self.backend.stt(pcm)
                log.info("you: %s  (stt %.1fs)", text, time.time() - t0)
            else:
                log.info("you (typed): %s", text)
            if not text:
                return
            self.history.append({"role": "user", "content": text})
            self.history = self.history[-12:]
            reply = await self.backend.chat(self.history)
            log.info("chico: %s  (+%.1fs)", reply, time.time() - t0)
            if not reply:
                log.warning("empty reply from the model, nothing to say")
                return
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
            try:
                await self.send_state("listening", error=str(e)[:200])
            except Exception:
                pass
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
            else:
                await sess.on_text(msg)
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
        backend, name = GeminiBackend(), "Gemini %s / %s" % (
            os.environ.get("GEMINI_LLM_MODEL", "gemini-3.5-flash-lite"),
            os.environ.get("GEMINI_TTS_MODEL", "gemini-3.8-flash-lite-tts"))
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s", datefmt="%H:%M:%S")
    async with websockets.serve(lambda ws: handler(ws, backend), "0.0.0.0", PORT, max_size=2**20):
        log.info("Chico server listening on ws://0.0.0.0:%d  (%s)", PORT, name)
        await asyncio.Future()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
