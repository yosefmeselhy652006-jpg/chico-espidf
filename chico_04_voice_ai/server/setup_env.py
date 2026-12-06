"""
إعداد شيكو: بيسألك على مفتاح Gemini، يتأكد إنه شغال فعلاً، ويكتب ملف .env لوحده.
مش محتاج تفتح أي ملف ولا تنسخ حاجة. شغّله بـ setup.bat
"""
import base64
import io
import json
import os
import sys
import time
import urllib.error
import urllib.request
import wave
from pathlib import Path

HERE = Path(__file__).parent
ENV = HERE / ".env"
BASE = os.environ.get("GEMINI_BASE_URL", "https://generativelanguage.googleapis.com").rstrip("/")
URL = BASE + "/v1beta/interactions"

LLM_CANDIDATES = ["gemini-3.5-flash-lite", "gemini-3.1-flash-lite", "gemini-3.8-flash"]
TTS_CANDIDATES = ["gemini-3.8-flash-lite-tts", "gemini-3.8-flash-tts", "gemini-3.1-flash-tts-preview"]
STT_CANDIDATES = ["gemini-3.5-transcribe", "gemini-3.5-flash-lite"]


def line(t=""):
    print(t, flush=True)


def mask(key):
    key = key or ""
    if len(key) <= 10:
        return "****"
    return key[:6] + "..." + key[-4:]


def post(key, payload, timeout=45):
    body = json.dumps(payload).encode("utf-8")
    req = urllib.request.Request(URL, data=body, method="POST", headers={
        "Content-Type": "application/json", "x-goog-api-key": key})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        raw = e.read().decode("utf-8", "replace")
        msg = raw
        try:
            msg = (json.loads(raw).get("error") or {}).get("message") or raw
        except Exception:
            pass
        raise RuntimeError("HTTP %d: %s" % (e.code, msg[:300])) from None
    except urllib.error.URLError as e:
        raise RuntimeError("network: %s" % e.reason) from None


def text_of(it):
    out = []
    for step in it.get("steps") or []:
        if step.get("type") != "model_output":
            continue
        for c in step.get("content") or []:
            if c.get("type") == "text" and c.get("text"):
                out.append(c["text"])
    return "".join(out)


def audio_len(it):
    for step in it.get("steps") or []:
        for c in step.get("content") or []:
            if c.get("type") != "audio" or not c.get("data"):
                continue
            raw = base64.b64decode(c["data"])
            rate = int(c.get("sample_rate") or 0)
            if raw[:4] == b"RIFF":
                with wave.open(io.BytesIO(raw)) as w:
                    rate = w.getframerate()
                    raw = w.readframes(w.getnframes())
            return len(raw) / 2 / (rate or 24000)
    return 0.0


def explain(err):
    t = str(err)
    if "API key not valid" in t or "API_KEY_INVALID" in t or "HTTP 400" in t and "key" in t.lower():
        return "المفتاح ده مش مقبول. اتأكد إنك نسخت المفتاح كله من aistudio.google.com/apikey وجرب تاني."
    if "HTTP 403" in t or "PERMISSION_DENIED" in t:
        return "المفتاح موجود بس مش مسموح له يستخدم الموديل ده. افتح aistudio.google.com/apikey واعمل مفتاح جديد في نفس المشروع."
    if "HTTP 429" in t or "RESOURCE_EXHAUSTED" in t:
        return "المفتاح شغال بس عدّى حد الاستخدام دلوقتي. استنى دقيقة وجرب تاني."
    if "HTTP 404" in t or "NOT_FOUND" in t:
        return "الموديل مش موجود للمفتاح ده. جرب مفتاح جديد."
    if "network" in t.lower() or "getaddrinfo" in t or "timed out" in t.lower():
        return "مفيش اتصال بالنت. اتأكد إن اللابتوب على النت وجرب تاني."
    return "حصل خطأ: " + t[:300]


def read_env():
    vals = {}
    if ENV.exists():
        for ln in ENV.read_text(encoding="utf-8").splitlines():
            ln = ln.strip()
            if ln and not ln.startswith("#") and "=" in ln:
                k, v = ln.split("=", 1)
                vals[k.strip()] = v.strip().strip('"').strip("'")
    return vals


def clean_key(raw):
    k = raw.strip().strip('"').strip("'")
    k = k.replace("\u200b", "").replace("\ufeff", "")
    if "=" in k:
        k = k.split("=", 1)[1].strip()
    return k.replace(" ", "")


def pick(key, candidates, what, test):
    """جرّب الموديلات بالترتيب وأرجع أول واحد شغال."""
    last = None
    for m in candidates:
        try:
            return m, test(m)
        except Exception as e:
            last = e
            line("  (%s: %s مش شغال، بجرب غيره)" % (what, m))
    raise last


def main():
    line("=" * 46)
    line("  إعداد شيكو 🤖")
    line("=" * 46)
    line()

    old = read_env()
    old_key = old.get("GEMINI_API_KEY", "")
    if old_key and not old_key.startswith("ضع"):
        line("في مفتاح محفوظ قبل كده: %s" % mask(old_key))
        line("لو عايز تسيبه زي ما هو، دوس Enter على طول.")
        line()

    for attempt in range(1, 4):
        if attempt == 1 and old_key and not old_key.startswith("ضع"):
            line("المفتاح (أو Enter لو هتسيبه):")
        else:
            line("الصق مفتاح Gemini هنا ودوس Enter:")
        try:
            raw = input("> ")
        except EOFError:
            raw = ""
        key = clean_key(raw) or old_key
        if not key or key.startswith("ضع"):
            line("مفيش مفتاح. هات المفتاح من aistudio.google.com/apikey الأول.")
            line()
            continue
        if not key.startswith("AIza"):
            line("تحذير: المفاتيح بتاعة جوجل بتبدأ بـ AIza عادةً. هجرب برضه.")

        line()
        line("بجرب المفتاح...")
        try:
            t0 = time.time()
            it = post(key, {"model": LLM_CANDIDATES[0], "store": False,
                            "input": "قول كلمة واحدة بس: تمام"})
            reply = text_of(it).strip()
            llm_model = LLM_CANDIDATES[0]
            line("  ✅ المفتاح شغال (%.1f ثانية)" % (time.time() - t0))
            if reply:
                line("  رد الموديل: %s" % reply[:80])
        except Exception as e:
            line("  ❌ " + explain(e))
            line()
            if attempt < 3:
                line("جرب تلزق المفتاح تاني (من غير مسافات):")
                line()
                continue
            line("مش عارف أظبط المفتاح. ابعتلي صورة الشاشة دي.")
            return 1

        # جرّب موديل الكلام لو الأول مش متاح
        if not reply:
            try:
                llm_model, _ = pick(key, LLM_CANDIDATES[1:], "موديل",
                                    lambda m: text_of(post(key, {"model": m, "store": False, "input": "hi"})))
            except Exception:
                pass

        line()
        line("بجرب الصوت...")
        tts_model = None
        for m in TTS_CANDIDATES:
            try:
                it = post(key, {"model": m, "store": False,
                                "input": [{"type": "user_input", "content": [{"type": "text", "text": "أهلاً يا يوستف"}]}],
                                "response_format": {"type": "audio", "mime_type": "audio/l16", "sample_rate": 16000},
                                "generation_config": {"speech_config": [{"voice": "Kore"}]}})
                secs = audio_len(it)
                if secs > 0:
                    tts_model = m
                    line("  ✅ الصوت شغال (%.1f ثانية كلام جاهز)" % secs)
                    break
                line("  (%s رجع من غير صوت، بجرب غيره)" % m)
            except Exception as e:
                line("  (%s: %s)" % (m, explain(e)))
        if not tts_model:
            line("  ⚠️ الصوت مش شغال بالمفتاح ده. السيرفر هيفتح بس ممكن يرد من غير صوت.")
            tts_model = TTS_CANDIDATES[0]

        stt_model = STT_CANDIDATES[0]
        try:
            it = post(key, {"model": stt_model, "store": False, "input": [
                {"type": "text", "text": "Transcribe the speech. Output only the transcript."},
                {"type": "audio", "data": base64.b64encode(wav_tone()).decode(), "mime_type": "audio/wav"}]})
            line("  ✅ تحويل الكلام لنص شغال (%s)" % stt_model)
        except Exception as e:
            stt_model = STT_CANDIDATES[1]
            line("  (تحويل الكلام بـ %s مش شغال، هستخدم %s)" % (STT_CANDIDATES[0], stt_model))

        ENV.write_text(
            "# اتكتب أوتوماتيك بـ setup.bat - متبعتهوش لحد ومتنشرش المفتاح\n"
            "GEMINI_API_KEY=%s\n"
            "GEMINI_LLM_MODEL=%s\n"
            "GEMINI_TTS_MODEL=%s\n"
            "GEMINI_STT_MODEL=%s\n"
            "GEMINI_VOICE=Kore\n" % (key, llm_model, tts_model, stt_model),
            encoding="utf-8")
        line()
        line("=" * 46)
        line("  ✅ تمام! كل حاجة متظبطة وملف .env اتكتب لوحده.")
        line("=" * 46)
        line()
        line("الخطوة اللي بعدها: دوس دبل كليك على run_server.bat")
        line("وسيب النافذة السودة مفتوحة.")
        return 0

    line()
    line("خلصت المحاولات. شغّل setup.bat تاني لما يكون معاك مفتاح.")
    return 1


def wav_tone():
    """نغمة قصيرة بدل الكلام، عشان نتأكد إن الموديل قابِل الملف الصوتي."""
    import array
    import math
    rate = 16000
    n = int(rate * 1.0)
    samples = array.array("h", [int(3000 * math.sin(2 * math.pi * 440 * i / rate)) for i in range(n)])
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(samples.tobytes())
    return buf.getvalue()


if __name__ == "__main__":
    sys.exit(main())
