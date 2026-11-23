#!/usr/bin/env python3
"""Проверяет, что иконка окна (группа 101, IDR_MAINFRAME) в libcef.dll — иконка Avero.

Использование: python tools/check_icon.py <libcef.dll> [resources/icon.ico]
Сравнивает размеры картинок группы 101 с размерами в icon.ico. Нужен pefile.
"""
import struct
import sys

import pefile

RT_GROUP_ICON = 14


def ico_sizes(path):
    data = open(path, "rb").read()
    count = struct.unpack_from("<H", data, 4)[0]
    sizes = set()
    for i in range(count):
        w, h = data[6 + 16 * i], data[7 + 16 * i]
        sizes.add((w or 256, h or 256))
    return sizes


def group_sizes(dll, group_id):
    pe = pefile.PE(dll, fast_load=True)
    pe.parse_data_directories(
        directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_RESOURCE"]])
    for t in pe.DIRECTORY_ENTRY_RESOURCE.entries:
        if t.id != RT_GROUP_ICON:
            continue
        for e in t.directory.entries:
            if e.id != group_id:
                continue
            entry = e.directory.entries[0].data.struct
            data = pe.get_data(entry.OffsetToData, entry.Size)
            count = struct.unpack_from("<H", data, 4)[0]
            return {((data[6 + 14 * i] or 256), (data[7 + 14 * i] or 256))
                    for i in range(count)}
    return None


def main():
    # Консоль Windows по умолчанию не печатает кириллицу.
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    dll = sys.argv[1]
    ico = sys.argv[2] if len(sys.argv) > 2 else "resources/icon.ico"
    expected = ico_sizes(ico)
    got = group_sizes(dll, 101)
    print(f"Иконка 101 в {dll}: {sorted(got) if got else 'нет'}; ожидается {sorted(expected)}")
    if got != expected:
        sys.exit("Иконка окна Avero не установлена в libcef.dll")


if __name__ == "__main__":
    main()
