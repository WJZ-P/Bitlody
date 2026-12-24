"""Uses a finished package like a person who has just downloaded it: installs it, starts it, makes a few bars of music
through the interface for AIs, listens, saves, exports, quits and removes it again.

    python scripts/ci/smoke.py <setup.exe or .dmg> <folder for pictures and files>

The tests never start the application itself with its window, its renderer and its installer. This does, on the systems
people have. The window has to be on a real desktop, but nobody needs to look at it.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

WINDOWS = os.name == "nt"
NOTES = "[Drums]\nkick/16: X--- x--- X--- x-x- | %x3\nhat/8: xxxx xxxx | %x3\n[Bass]\nbass/8: A1! A1 A2 A1:2 G1 A1 C2 | % | F1! F1 F2 F1:2 E1 F1 A1 | G1:6 B1:2"
facts = []


def run(command, seconds=60, **more):
    return subprocess.run([str(c) for c in command], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=seconds, **more)


def wait_for(there, seconds, what):
    end = time.time() + seconds
    while time.time() < end:
        if found := there():
            return found
        time.sleep(0.5)
    raise SystemExit(f"error: {what}: not within {seconds} s")


def install(package, work):
    if not WINDOWS:
        disk = work / "disk"
        run(["hdiutil", "attach", "-nobrowse", "-readonly", "-mountpoint", disk, package], check=True)
        try:
            shutil.copytree(disk / "Bitlody.app", work / "Bitlody.app", symlinks=True)
        finally:
            run(["hdiutil", "detach", disk])
        programs = work / "Bitlody.app/Contents/MacOS"
        return programs / "Bitlody", programs / "bitlody-cli"
    run([package, "/S"], 180, check=True)
    folder = Path(os.environ["ProgramFiles"]) / "Bitlody"
    wait_for(lambda: (folder / "Uninstall.exe").exists(), 60, "installing")
    kind = run(["reg", "query", r"HKCR\Bitlody.Song\shell\open\command", "/ve"]).stdout
    if "Bitlody.exe" not in kind:
        raise SystemExit("error: songs are not registered: " + kind)
    unexpected = [f.name for f in folder.iterdir() if f.name not in {"Bitlody.exe", "bitlody-cli.exe", "song.ico", "LICENSE.txt", "THIRD-PARTY-LICENSES.txt", "Uninstall.exe"}]
    if unexpected:
        raise SystemExit(f"error: the package brings along what nobody needs: {unexpected}")
    return folder / "Bitlody.exe", folder / "bitlody-cli.exe"


def uninstall():
    folder = Path(os.environ["ProgramFiles"]) / "Bitlody"
    run([folder / "Uninstall.exe", "/S"], 120)
    wait_for(lambda: not (folder / "Bitlody.exe").exists(), 60, "removing the program")
    if run(["reg", "query", r"HKCR\Bitlody.Song"]).returncode == 0:
        raise SystemExit("error: the uninstaller leaves the type of the songs behind")


def photograph(path):
    """The real screen with the window on it, which shows what the renderer has done. Only where that is allowed."""
    if WINDOWS:
        script = ("Add-Type -AssemblyName System.Windows.Forms,System.Drawing; $b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds; "
                  "$i=New-Object System.Drawing.Bitmap $b.Width,$b.Height; [System.Drawing.Graphics]::FromImage($i).CopyFromScreen($b.Location,[System.Drawing.Point]::Empty,$b.Size); "
                  f"$i.Save('{path}'); $n=0; $black=0; for($x=0;$x -lt $b.Width;$x+=9){{for($y=0;$y -lt $b.Height;$y+=9){{$n++; $p=$i.GetPixel($x,$y); if($p.R+$p.G+$p.B -lt 12){{$black++}}}}}}; [int](100*$black/$n)")
        r = run(["powershell", "-NoProfile", "-Command", script])
        black = int(r.stdout.strip() or 0)
        facts.append(f"{black} % of the screen is black")
        if black > 30:
            raise SystemExit("error: the window stays black")


def main():
    package, out = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    out.mkdir(parents=True, exist_ok=True)
    work = out / "work"
    work.mkdir()
    settings = work / "settings"
    program, cli = install(package, work)

    began = time.time()
    app = subprocess.Popen([str(program), "--settings-dir", str(settings)])
    try:
        def call(command, seconds=60, **parameters):
            file = work / "parameters.json"
            file.write_text(json.dumps(parameters), encoding="utf-8")
            r = run([cli, "--settings-dir", settings, "--no-launch", "call", "--save", out / (command + ".png"), command, "--file", file], seconds)
            if r.returncode != 0:
                raise SystemExit(f"error: {command}: {r.stdout}{r.stderr}")
            return r.stdout

        def answers():
            if app.poll() is not None:
                raise SystemExit(f"error: the program ended by itself with {app.returncode}")
            r = run([cli, "--settings-dir", settings, "--no-launch", "status"])
            return r.stdout if r.returncode == 0 else None

        status = wait_for(answers, 90, "the program does not answer")
        facts.append(f"answers after {time.time() - began:.1f} s")
        facts.extend(line for line in status.splitlines() if line.startswith("audio"))
        call("track_add", name="Drums", sound="drums")
        call("track_add", name="Bass", sound="chip")
        call("notes_write", text=NOTES)
        call("ui_input", events=[{"type": "key", "key": "escape"}])        # the welcome page of the first start
        call("transport_play")
        time.sleep(3)
        call("ui_screenshot")
        photograph(out / "screen.png")
        call("transport_stop")
        song = work / "Smoke test.bitlody"
        call("song_save_as", path=str(song))
        facts.append(call("export_audio", 120, file=str(work / "Smoke test.flac")).strip())
        for file in (song, work / "Smoke test.flac"):
            if not file.exists() or file.stat().st_size < 1000:
                raise SystemExit(f"error: {file.name} is missing or empty")
        call("app_quit")
        if app.wait(30) != 0:
            raise SystemExit(f"error: the program ended with {app.returncode}")
    finally:
        if app.poll() is None:
            app.kill()
            app.wait()
        for log in settings.rglob("*.log"):
            text = log.read_text(encoding="utf-8", errors="replace")
            print(text)
            facts.extend(line for line in text.splitlines() if re.search(r"started in|OpenGL|render|rror", line))
    if WINDOWS:
        uninstall()
    shutil.rmtree(work, ignore_errors=True)


def annotate(kind, text):
    print(f"::{kind} title=the finished program::" + text.replace("%", "%25").replace("\r", "").replace("\n", "%0A"))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    try:
        main()
    except (SystemExit, subprocess.SubprocessError, OSError) as problem:
        annotate("error", str(problem) + "\n" + "\n".join(facts)[-2500:])
        sys.exit(1)
    annotate("notice", "\n".join(facts)[-3000:])
