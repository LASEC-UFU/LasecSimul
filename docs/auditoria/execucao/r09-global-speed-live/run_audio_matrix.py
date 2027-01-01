"""Run audio capture at all product speeds and preserve labeled output."""
import pathlib
import subprocess

ROOT = pathlib.Path(__file__).resolve().parents[4]
HERE = pathlib.Path(__file__).resolve().parent
EXE = ROOT / "core/build/Release/audio_capture_test.exe"
FACTORS = ("1", "1.5", "2", "2.5", "3", "0")


def main():
    with (HERE / "audio-capture-matrix.log").open("w", encoding="utf-8", newline="\n") as log:
        for hz in (44_100, 48_000):
            for factor in FACTORS:
                log.write(f"AUDIO_REQUEST factor={factor} sampleRateHz={hz}\n")
                log.flush()
                run = subprocess.run([str(EXE), factor, str(hz), "0"], cwd=ROOT,
                                     capture_output=True, text=True, encoding="utf-8", errors="replace")
                log.write(run.stdout)
                log.write(run.stderr)
                log.flush()
                if run.returncode:
                    raise SystemExit(f"audio factor={factor} Hz={hz} failed ({run.returncode})")
                print(f"audio factor={factor} Hz={hz} passed", flush=True)


if __name__ == "__main__":
    main()
