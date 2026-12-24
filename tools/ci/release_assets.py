"""Stage identical release assets on GitHub and Gitee and verify public downloads."""
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import secrets
import ssl
import time
import urllib.error
import urllib.parse
import urllib.request

from release_git import GITHUB, GITEE, REPO

API = {GITHUB: "https://api.github.com", GITEE: "https://gitee.com/api/v5"}


def multipart(file, prefix, suffix):
    # urllib calls sendall once per yielded chunk. Set Content-Length explicitly
    # so the server still receives one ordinary multipart form (not chunked HTTP).
    yield prefix
    total = 0
    with file.open("rb") as stream:
        while chunk := stream.read(256 * 1024):
            yield chunk
            total += len(chunk)
            if total % (8 << 20) == 0:
                print("Gitee sent", total >> 20, "MiB", flush=True)
    yield suffix


def api(remote, path, *, method="GET", payload=None, attachment=None, missing_ok=False):
    """Credentials go only to the fixed API endpoint; never follow redirects."""
    base = API[remote]
    token = os.environ["GH_TOKEN" if remote == GITHUB else "GITEE_TOKEN"]
    headers = {"Authorization": "token " + token}
    data = None
    if attachment is not None:
        if remote == GITHUB:
            data = attachment.read_bytes()
            base = "https://uploads.github.com"
            headers["Content-Type"] = "application/octet-stream"
            path += "/assets?name=" + attachment.name
        else:
            boundary = secrets.token_hex(24)
            headers["Content-Type"] = "multipart/form-data; boundary=" + boundary
            prefix = (f'--{boundary}\r\nContent-Disposition: form-data; name="file"; '
                      f'filename="{attachment.name}"\r\nContent-Type: application/octet-stream\r\n\r\n')
            prefix = prefix.encode()
            suffix = f"\r\n--{boundary}--\r\n".encode()
            headers["Content-Length"] = str(len(prefix) + attachment.stat().st_size + len(suffix))
            data = multipart(attachment, prefix, suffix)
            path += "/attach_files"
    elif payload is not None:
        data = json.dumps(payload, ensure_ascii=False).encode()
        headers["Content-Type"] = "application/json; charset=utf-8"
    req = urllib.request.Request(f"{base}/repos/{REPO}/{path}", data, headers, method=method)
    # Disable redirects even for GET requests with Authorization headers.
    client = urllib.request.build_opener(NoRedirect)
    try:
        with client.open(req, timeout=240) as response:
            return json.load(response)
    except urllib.error.HTTPError as exc:
        if missing_ok and exc.code == 404:
            return None
        raise RuntimeError(f"{base} {method} {path}: HTTP {exc.code}") from None


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


def publish(remote, sha, manifest, assets):
    """Never overwrite attachments. A retry completes missing files on the same tag."""
    tag = manifest["tag"]
    title = "OpenPAL4 Switch " + manifest["versionName"]
    body = (manifest["releaseNotes"] + "\n\n"
            "已安装：在启动器选择右上角的下载图标（旧版选择「检查更新」），下载并确认安装。\n"
            "首次安装：将 .nro 改名为 pal4_vulkan.nro，放在 sdmc:/switch/pal4-vulkan/，"
            "从 hbmenu 打开并导入自己制作的 .pal4data。不含原版游戏资源。\n\n"
            "Source: " + sha)
    info = dict(tag_name=tag, name=title, body=body, target_commitish=sha)
    release = api(remote, "releases/tags/" + tag, missing_ok=True)
    if not release:
        release = api(remote, "releases", method="POST", payload=dict(info, prerelease=True))
    if release["tag_name"] != tag or release.get("draft") or sha not in release["body"]:
        raise ValueError("Unexpected release for " + tag)
    path = "releases/" + str(int(release["id"]))
    names = [a["name"] for a in release["assets"]]
    for asset in assets:
        if names.count(asset.name) > 1:
            raise ValueError("Duplicate attachment: " + asset.name)
        if asset.name in names:
            continue
        for attempt in range(3):
            print("Uploading", remote, asset.name, "attempt", attempt + 1, flush=True)
            try:
                if not api(remote, path, method="POST", attachment=asset)["id"]:
                    raise RuntimeError("Missing attachment ID")
                break
            except (OSError, http.client.HTTPException):
                # A disconnect can happen after acceptance. Never blindly replay a POST.
                time.sleep(10)
                uploaded = api(remote, path)["assets"]
                if sum(item["name"] == asset.name for item in uploaded) == 1:
                    break
                if attempt == 2:
                    raise
    if release["prerelease"]:
        flags = {"make_latest": "false"} if remote == GITHUB else {}
        api(remote, path, method="PATCH", payload=dict(info, prerelease=False, **flags))
    state = api(remote, "releases/tags/" + tag)
    if state["prerelease"] or state.get("draft"):
        raise RuntimeError("Release not published: " + tag)


class PublicDownload(urllib.request.HTTPRedirectHandler):
    """Mirror the installed Switch launcher's allowed Gitee redirect paths."""
    def __init__(self, remote, filename, raw_path=None):
        self.remote = remote
        self.filename = filename
        self.raw_path = raw_path

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        parsed = urllib.parse.urlsplit(newurl)
        if parsed.scheme != "https" or parsed.fragment:
            raise ValueError("Untrusted release redirect")
        if self.raw_path is not None:
            allowed = (self.remote == GITEE and parsed.netloc == "raw.giteeusercontent.com" and
                       parsed.path == f"/{REPO}/raw/{self.raw_path}")
        elif self.remote == GITHUB:
            allowed = parsed.netloc == "release-assets.githubusercontent.com"
        else:
            name = re.escape(self.filename)
            allowed = ((parsed.netloc == "gitee.com" and not parsed.query and
                        re.fullmatch(f"/{REPO}/attach_files/[0-9]+/download/{name}", parsed.path)) or
                       (parsed.netloc == "foruda.gitee.com" and
                        re.fullmatch(f"/attach_file/[0-9]+/{name}", parsed.path, re.ASCII | re.I)))
        if not allowed:
            raise ValueError("Unexpected release redirect host/path: " + parsed.netloc)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def verify_public(remote, manifest, file, *, raw_path=None):
    base = remote.removesuffix(".git")
    if raw_path:
        url = (base + "/raw/" + raw_path if remote == GITEE else
               f"https://raw.githubusercontent.com/{REPO}/{raw_path}")
    else:
        url = f"{base}/releases/download/{manifest['tag']}/{file.name}"
    handlers = [PublicDownload(remote, file.name, raw_path)]
    if remote == GITEE:
        ca = Path(__file__).resolve().parents[2] / "game/ports/switch/certs/TrustAsia_TLS_RSA_Root_CA.pem"
        handlers.append(urllib.request.HTTPSHandler(context=ssl.create_default_context(cafile=ca)))
    opener = urllib.request.build_opener(*handlers)
    expected = file.read_bytes()
    for delay in (0, 5, 15, 30, 60):
        time.sleep(delay)
        try:
            with opener.open(url, timeout=240) as stream:
                if stream.read(len(expected) + 1) == expected:
                    print("Verified anonymously:", url, len(expected), hashlib.sha256(expected).hexdigest())
                    return
        except (OSError, http.client.HTTPException) as exc:
            print("Readback retry:", url, type(exc).__name__, getattr(exc, "code", ""))
    raise RuntimeError("Public readback failed: " + url)
