import sys

needles = [
    "多人联机在第四阶段接入",
    "第 3 阶段",
    "第三阶段 · 方块世界",
    "世界生成将在第二阶段实现",
    "v0.3.0",
    "worldtest",
]

for path in sys.argv[1:]:
    data = open(path, "rb").read()
    print(path, len(data), "bytes")
    for n in needles:
        print("   %-28s %s" % (n, n.encode("utf-8") in data))
