#!/usr/bin/env python3
"""Заменяет название «Chromium» на «Avero» в языковых файлах CEF (locales/*.pak).

Использование: python3 tools/brand_paks.py <папка locales>

Так в меню, заголовках окон и настройках браузер называется Avero.
Файлы .pak (версия 5): заголовок, таблица ресурсов (id, смещение), псевдонимы,
затем данные. Строки в языковых файлах — UTF-8. Повторный запуск безопасен.
"""
import glob
import os
import re
import struct
import sys

# Только слово целиком: не трогаем «ChromiumOS», адреса вроде «chromium.org».
PATTERN = re.compile(rb"Chromium(?![A-Za-z0-9_]|\.[A-Za-z])")
NAME = b"Avero"


def brand(path):
    data = open(path, "rb").read()
    version = struct.unpack_from("<I", data, 0)[0]
    if version != 5:
        raise ValueError(f"{path}: неизвестная версия .pak: {version}")
    count, aliases = struct.unpack_from("<HH", data, 8)
    header = data[:12]
    entries = [struct.unpack_from("<HI", data, 12 + 6 * i) for i in range(count + 1)]
    alias_start = 12 + 6 * (count + 1)
    alias_table = data[alias_start:alias_start + 4 * aliases]

    resources = []
    changed = 0
    for i in range(count):
        rid, off = entries[i]
        chunk = data[off:entries[i + 1][1]]
        new = PATTERN.sub(NAME, chunk)
        changed += new != chunk
        resources.append((rid, new))

    # Пересобираем: смещения сдвигаются, если длина строк изменилась.
    offset = alias_start + len(alias_table)
    table = b""
    body = b""
    for rid, chunk in resources:
        table += struct.pack("<HI", rid, offset + len(body))
        body += chunk
    table += struct.pack("<HI", 0, offset + len(body))  # конечная запись
    with open(path + ".tmp", "wb") as f:
        f.write(header + table + alias_table + body)
    os.replace(path + ".tmp", path)
    return changed


def main():
    # Консоль Windows по умолчанию не печатает кириллицу.
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    total = 0
    files = sorted(glob.glob(os.path.join(sys.argv[1], "*.pak")))
    for path in files:
        total += brand(path)
    print(f"Avero: название заменено в {total} строках, файлов: {len(files)}")


if __name__ == "__main__":
    main()
