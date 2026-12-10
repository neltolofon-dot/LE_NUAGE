#!/usr/bin/env python3
"""Launch the real local API and Qt preview without exposing signing keys."""
import json
import os
import pathlib
import re
import secrets
import signal
import stat
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent


def private(path, directory=False):
    if os.name == "nt":
        # Windows has no POSIX uid/mode: Qt only mirrors the read-only attribute.
        # Require a real file or directory (not a link/reparse point); the profile
        # inherits the user-private ACL of %LOCALAPPDATA%.
        present = path.is_dir() if directory else path.is_file()
        if not present or path.is_symlink() or (path.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT):
            raise RuntimeError("Le profil doit être un fichier ou dossier réel, sans lien symbolique.")
        return
    info = path.lstat()
    expected = stat.S_ISDIR if directory else stat.S_ISREG
    if (not expected(info.st_mode) or info.st_uid != os.getuid()
            or stat.S_IMODE(info.st_mode) != (0o700 if directory else 0o600)):
        raise RuntimeError("Le profil doit appartenir à l'utilisateur (0700/0600), sans lien symbolique.")


def write_new(path, content):
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as stream:
        stream.write(content)


def main():
    if os.name == "nt" and os.environ.get("NIMBUS_WINDOWS_PRIVATE_PROFILE_CONFIRMED") != "1":
        raise RuntimeError("Vérifier l’ACL NTFS privée et confirmer explicitement avant de créer le profil de démonstration.")
    if os.name != "nt" and not (os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
        raise RuntimeError("Ouvrir un terminal dans la session graphique pour lancer cet aperçu.")
    if os.name == "nt":
        base = pathlib.Path(os.environ.get("LOCALAPPDATA", str(pathlib.Path.home() / "AppData/Local")))
    else:
        base = pathlib.Path(os.environ.get("XDG_STATE_HOME", str(pathlib.Path.home() / ".local/state")))
    base.mkdir(parents=True, exist_ok=True)
    state = base / "nimbus-preview"
    try:
        state.mkdir(mode=0o700)
    except FileExistsError:
        pass
    private(state, directory=True)
    credentials, audit_key = state / "credentials.json", state / "audit.key"
    vault_key = state / "vault.key"
    existing = list(state.iterdir())
    if not existing:
        write_new(credentials, json.dumps({
            "keyId": "local-preview", "actor": "", "secretHex": secrets.token_hex(32)
        }))
        write_new(audit_key, secrets.token_hex(32))
        write_new(vault_key, secrets.token_hex(32))
    if not credentials.exists() or not audit_key.exists():
        raise RuntimeError("Profil incomplet : aucune clé existante ne sera remplacée automatiquement.")
    private(credentials)
    private(audit_key)
    if not vault_key.exists():
        if (state / "secrets.sqlite").exists():
            raise RuntimeError("Clé du coffre absente : restaurer vault.key, sans recréer la clé.")
        write_new(vault_key, secrets.token_hex(32))
    private(vault_key)
    port = int(os.environ.get("NIMBUS_PREVIEW_PORT", "4545"))
    if not 1 <= port <= 65535:
        raise RuntimeError("Port d'aperçu invalide.")
    build = ROOT / "build-debug"
    configure = ["cmake", "-S", str(ROOT), "-B", str(build), "-DCMAKE_BUILD_TYPE=Debug"]
    if os.name == "nt" and not (build / "CMakeCache.txt").exists():
        # CMake's default Windows generator is Visual Studio/NMake; this project
        # requires a MinGW-w64 toolchain consistent with the Qt build.
        configure += ["-G", "Ninja", "-DCMAKE_C_COMPILER=gcc", "-DCMAKE_CXX_COMPILER=g++"]
    subprocess.run(configure, check=True)
    subprocess.run(["cmake", "--build", str(build), "--target",
                    "nimbus-api-server", "nimbus-console", "-j4"], check=True)
    if os.name == "nt":
        # qt_standard_project_setup() puts all Windows executables next to Qt DLLs.
        api, console = build / "nimbus-api-server.exe", build / "nimbus-console.exe"
    else:
        api, console = build / "nimbus-api/nimbus-api-server", build / "nimbus-console/nimbus-console"
    env = os.environ.copy()
    if env.get("QT_QPA_PLATFORM") in ("offscreen", "minimal"):
        env.pop("QT_QPA_PLATFORM")
    env.update(NIMBUS_STATE_DIR=str(state), NIMBUS_KEY_FILE=str(credentials),
               NIMBUS_AUDIT_KEY_FILE=str(audit_key), NIMBUS_VAULT_KEY_FILE=str(vault_key),
               NIMBUS_PORT=str(port), NIMBUS_DEMO="1")
    env.pop("NIMBUS_BOOTSTRAP", None)
    with credentials.open(encoding="utf-8") as stream:
        profile = json.load(stream)
    if not profile.get("actor"):
        bootstrap = subprocess.run([str(api)], env=dict(env, NIMBUS_BOOTSTRAP="1"),
                                   capture_output=True, text=True, timeout=15)
        actor = re.search(r": ([0-9a-f]{32})", bootstrap.stderr)
        if bootstrap.returncode or not actor:
            raise RuntimeError("Le provisionnement local a échoué ; le profil est conservé.")
        profile["actor"] = actor.group(1)
        # Replace only this launcher's own validated profile, keeping mode 0600.
        temporary = state / ("credentials-" + secrets.token_hex(8) + ".tmp")
        write_new(temporary, json.dumps(profile))
        temporary.replace(credentials)
    log = state / "server.log"
    if log.exists():
        private(log)
    else:
        write_new(log, "")
    with log.open("w", encoding="utf-8") as output:
        server = subprocess.Popen([str(api)], env=env, stdout=output, stderr=output)
        try:
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                if server.poll() is not None:
                    raise RuntimeError("L'API a refusé le démarrage ; voir " + str(log))
                if "Loopback API listening on " in log.read_text(encoding="utf-8"):
                    break
                time.sleep(0.05)
            else:
                raise RuntimeError("Délai de démarrage API dépassé.")
            print("Démonstration locale : moteur réel, IAM, audit, coffre et facturation.", flush=True)
            print("Profil privé : " + str(state) + " (aucune clé affichée).", flush=True)
            return subprocess.call([str(console), "--credentials", str(credentials),
                                    "--port", str(port)], env=env)
        finally:
            if server.poll() is None:
                server.send_signal(signal.SIGTERM)
                try:
                    server.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    server.kill()
                    server.wait()


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print("Aperçu indisponible : " + str(error), file=sys.stderr)
        sys.exit(1)
