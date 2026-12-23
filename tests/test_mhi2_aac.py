"""AAC-LC for music over Wi-Fi on the TT: real packets through FAAD2 and the wireless audio queue."""
import importlib.util
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOUND = ("aevalsrc='0.3*sin(2*PI*440*t)+0.2*sin(2*PI*3100*t)*sin(2*PI*2*t)"
         "|0.3*sin(2*PI*660*t)+0.1*sin(2*PI*9000*t)':s=48000:d=5")


def packets(adts):
    out = b""
    while adts:
        assert adts[0] == 0xFF and adts[1] & 0xF6 == 0xF0, "not ADTS"
        length = (adts[3] & 3) << 11 | adts[4] << 3 | adts[5] >> 5
        au = adts[7 if adts[1] & 1 else 9:length]
        out += len(au).to_bytes(2, "big") + au
        adts = adts[length:]
    return out


class AacTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("ffmpeg"), "needs ffmpeg")
    def test_music(self):
        spec = importlib.util.spec_from_file_location("build_faad", ROOT / "hook/mhi2/build_faad.py")
        faad = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(faad)
        source = faad.fetch()
        opus = next((p for p in ("/opt/homebrew/include/opus", "/usr/include/opus")
                     if Path(p, "opus.h").exists()), None)
        self.assertTrue(opus, "needs the opus headers")
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            encoders = subprocess.run(["ffmpeg", "-hide_banner", "-encoders"], capture_output=True, text=True).stdout
            encoder = ["aac_at"] if " aac_at " in encoders else ["aac", "-aac_pns", "0"]
            subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", SOUND, "-c:a", *encoder,
                            "-b:a", "256k", tmp / "in.aac"], check=True)
            subprocess.run(["ffmpeg", "-v", "error", "-i", tmp / "in.aac", "-f", "s16le", tmp / "ref.pcm"], check=True)
            (tmp / "in.au").write_bytes(packets((tmp / "in.aac").read_bytes()))
            defines = [d.replace('\\"', '"') for d in faad.DEFINES.split()]
            strict = ["-fsanitize=address,undefined", "-O1", "-g", "-std=gnu99"]
            common = ["cc", *strict, "-w", *defines, "-I", source / "include", "-I", source / "libfaad", "-c"]
            for c in (source / "libfaad").glob("*.c"):
                subprocess.run([*common, c, "-o", tmp / (c.stem + ".o")], check=True)
            library = "/opt/homebrew/lib" if opus.startswith("/opt") else "/usr/lib"
            subprocess.run(["cc", *strict, "-Wall", "-Wextra", "-I", opus, "-I", source / "include",
                            ROOT / "tests/mhi2_aac_decoder_test.c", ROOT / "hook/mhi2/aac_decoder.c",
                            ROOT / "hook/wireless/audio_codec.c", ROOT / "hook/wireless/audio_queue.c",
                            *tmp.glob("*.o"), "-L", library, "-lopus", "-lpthread", "-lm", "-o", tmp / "test"], check=True)
            result = subprocess.run([tmp / "test", tmp / "in.au", tmp / "ref.pcm"], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stderr)
            print(result.stdout.strip())


if __name__ == "__main__":
    unittest.main()
