"""
بيتأكد إن مايك اللابتوب والسماعة شغالين قبل العرض.
شغّله بـ test_laptop_sound.bat
"""
import sys
import time

import numpy as np

RATE = 16000


def main():
    try:
        import sounddevice as sd
    except Exception as e:
        print("مكتبة الصوت مش متسطبة:", e)
        print("شغّل setup.bat الأول.")
        return 1

    print("=" * 46)
    print("  فحص المايك والسماعة")
    print("=" * 46)
    try:
        din = sd.query_devices(kind="input")
        dout = sd.query_devices(kind="output")
    except Exception as e:
        print("مش لاقي مايك أو سماعة:", e)
        return 1
    print("المايك:  ", din["name"])
    print("السماعة:", dout["name"])
    print()

    print("هسجل 3 ثواني... اتكلم بصوت عادي (قول: تجربة واحد اتنين تلاتة)")
    for i in (3, 2, 1):
        print("  ", i, flush=True)
        time.sleep(1)
    print("  سجل بقالي...")
    try:
        rec = sd.rec(int(RATE * 3), samplerate=RATE, channels=1, dtype="int16")
        sd.wait()
    except Exception as e:
        print("المايك مش راضي يسجل:", e)
        return 1
    peak = int(np.abs(rec).max())
    rms = float(np.sqrt(np.mean(rec.astype(np.float32) ** 2)))
    print("  أعلى مستوى: %d   المتوسط: %.0f" % (peak, rms))
    if peak < 500:
        print("  ⚠️ المايك ساكت خالص. اتأكد إنه مش مكتوم، أو جرّب مايك تاني.")
    else:
        print("  ✅ المايك بيلقط صوت.")

    print()
    print("هدوس نغمة على السماعة... اسمعها؟")
    try:
        t = np.arange(int(RATE * 1.2)) / RATE
        tone = (np.sin(2 * np.pi * 523 * t) * 9000).astype(np.int16)
        sd.play(tone, RATE)
        sd.wait()
        print("  ✅ النغمة اشتغلت (لو سمعتها يبقى الصوت تمام).")
    except Exception as e:
        print("  ⚠️ السماعة مش راضية تشتغل:", e)

    print()
    print("لو الاتنين تمام: شغّل run_server.bat وبعده run_laptop_demo.bat")
    return 0


if __name__ == "__main__":
    sys.exit(main())
