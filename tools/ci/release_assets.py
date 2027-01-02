"""Stage identical release assets on CNB and GitHub and verify public downloads."""
import hashlib
import http.client
import json
import os
import time
import urllib.error
import urllib.parse
import urllib.request

from release_git import CNB, GITHUB, HOSTS, REPO


def github_api(path, *, method="GET", payload=None, attachment=None, missing_ok=False):
    """Credentials go only to the fixed GitHub endpoints; never follow redirects."""
    base = "https://api.github.com"
    headers = {"Authorization": "token " + os.environ["GH_TOKEN"]}
    data = None
    if attachment is not None:
        data = attachment.read_bytes()
        base = "https://uploads.github.com"
        headers["Content-Type"] = "application/octet-stream"
        path += "/assets?name=" + attachment.name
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
    platform = manifest.get("platform", tag.split("-v")[0])
    title = "OpenPAL4 " + platform.capitalize() + " " + manifest["versionName"]
    body = (manifest.get("releaseNotes", "") + "\n\n"
            "已安装：在启动器选择右上角的下载图标（旧版选择「检查更新」），下载并确认安装。\n"
            "首次安装：已有自制软件安装环境可安装 OpenPAL4-HOME-" + manifest["versionName"] +
            ".nsp，打开 HOME 图标即可部署，无需另拷 NRO。后续直接在启动器更新。\n"
            "也可将 .nro 改名为 pal4_vulkan.nro，放在 sdmc:/switch/pal4-vulkan/，"
            "从 hbmenu 打开并导入自己制作的 .pal4data。不含原版游戏资源。\n\n"
            "Source: " + sha)
    if platform != "switch":
        body = manifest.get("releaseNotes", "") + "\n\nSource: " + sha
    return publish_page(remote, sha, tag, title, body, assets)


def publish_page(remote, sha, tag, title, body, assets):
    """Upload immutable files. Only the verified aggregate will become Latest."""
    if remote == CNB:
        from cnb_release import Client, publish_release
        return publish_release(Client(os.environ["CNB_TOKEN"]), tag, sha, assets, name=title, body=body)
    if remote != GITHUB:
        raise ValueError("Unknown release host")
    info = dict(tag_name=tag, name=title, body=body, target_commitish=sha)
    release = github_api("releases/tags/" + tag, missing_ok=True)
    if not release:
        release = github_api("releases", method="POST", payload=dict(info, prerelease=True))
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
                if not github_api(path, method="POST", attachment=asset)["id"]:
                    raise RuntimeError("Missing attachment ID")
                break
            except (OSError, http.client.HTTPException):
                # A disconnect can happen after acceptance. Never blindly replay a POST.
                time.sleep(10)
                uploaded = github_api(path)["assets"]
                if sum(item["name"] == asset.name for item in uploaded) == 1:
                    break
                if attempt == 2:
                    raise
    if release["prerelease"]:
        github_api(path, method="PATCH", payload=dict(info, prerelease=False, make_latest="false"))
    state = github_api("releases/tags/" + tag)
    if state["prerelease"] or state.get("draft"):
        raise RuntimeError("Release not published: " + tag)


class PublicDownload(urllib.request.HTTPRedirectHandler):
    """Raw manifests are direct; only assets can redirect to a platform CDN."""
    def __init__(self, remote, *, raw=False):
        if remote not in HOSTS:
            raise ValueError("Unknown release host")
        self.remote = remote
        self.raw = raw

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        parsed = urllib.parse.urlsplit(newurl)
        if self.raw or parsed.scheme != "https" or parsed.fragment:
            raise ValueError("Untrusted release redirect")
        if self.remote == CNB:
            allowed = parsed.netloc == "asset.cnb.cool" and parsed.path.startswith("/assets/")
        else:
            allowed = parsed.netloc == "release-assets.githubusercontent.com"
        if not allowed:
            raise ValueError("Unexpected release redirect host/path: " + parsed.netloc)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def verify_public(remote, manifest, file, *, raw_path=None):
    handler = PublicDownload(remote, raw=raw_path is not None)
    base = remote.removesuffix(".git")
    if remote == CNB:
        url = base + "/-/" + ("git/raw/" + raw_path if raw_path else
                              f"releases/download/{manifest['tag']}/{file.name}")
    elif raw_path:
        url = f"https://raw.githubusercontent.com/{REPO}/{raw_path}"
    else:
        url = f"{base}/releases/download/{manifest['tag']}/{file.name}"
    opener = urllib.request.build_opener(handler)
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
