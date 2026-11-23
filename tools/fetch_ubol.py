#!/usr/bin/env python3
"""Скачивает блокировщик uBlock Origin Lite (MV3) и распаковывает его в папку.

Использование: python3 tools/fetch_ubol.py <папка_назначения>

1. Пытается взять актуальную версию из Chrome Web Store (CRX).
2. Если Web Store недоступен — берёт закреплённую версию с GitHub.

uBlock Origin Lite — свободное ПО (GPLv3), https://github.com/uBlockOrigin/uBOL-home
Avero поставляет его без изменений.
"""
import io
import json
import shutil
import struct
import sys
import urllib.request
import zipfile

UBOL_ID = "ddkjiahejlhfcafbddmgiahcphecmpfh"
WEBSTORE_URL = (
    "https://clients2.google.com/service/update2/crx?response=redirect"
    "&prodversion=158.0&acceptformat=crx3&x=id%3D" + UBOL_ID + "%26uc")
FALLBACK_TAG = "uBOLite_2025.831.1814"
FALLBACK_URL = ("https://github.com/uBlockOrigin/uBOL-home/releases/download/"
                f"{FALLBACK_TAG}/{FALLBACK_TAG}.chromium.mv3.zip")


def download(url):
    req = urllib.request.Request(url, headers={"User-Agent": "Avero-build"})
    with urllib.request.urlopen(req, timeout=120) as r:
        return r.read()


def crx_to_zip(data):
    """CRX3 = заголовок 'Cr24' + версия + длина заголовка + zip-архив."""
    if data[:4] != b"Cr24":
        raise ValueError("не CRX-файл")
    version, header_len = struct.unpack("<II", data[4:12])
    if version != 3:
        raise ValueError(f"неизвестная версия CRX: {version}")
    return data[12 + header_len:]


def main():
    # Консоль Windows по умолчанию не печатает кириллицу.
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    dest = sys.argv[1]

    try:
        archive = crx_to_zip(download(WEBSTORE_URL))
        source = "Chrome Web Store"
    except Exception as e:  # сеть или формат
        print(f"Web Store недоступен ({e}), беру версию с GitHub")
        archive = download(FALLBACK_URL)
        source = "GitHub " + FALLBACK_TAG

    shutil.rmtree(dest, ignore_errors=True)
    with zipfile.ZipFile(io.BytesIO(archive)) as z:
        z.extractall(dest)
    # Подпись Web Store для распакованного расширения не нужна.
    shutil.rmtree(dest + "/_metadata", ignore_errors=True)

    with open(dest + "/manifest.json", encoding="utf-8") as f:
        manifest = json.load(f)
    print(f"uBlock Origin Lite {manifest['version']} ({source}) -> {dest}")


if __name__ == "__main__":
    main()
