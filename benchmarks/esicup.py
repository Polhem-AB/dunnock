"""The held-out instances: ESICUP strip-packing XML converted to the JSON of Sparrow's instances.

    python esicup.py XML_DIR OUT_DIR

XML_DIR holds dighe1.xml, dighe2.xml, han.xml and poly1a.xml to poly5b.xml from github.com/ESICUP/datasets
(2d_irregular, CC0-1.0); the Dockerfile downloads them at a pinned commit and checks their sha256. Each piece's
polygon is moved to the origin, made counter-clockwise and closed, with its demand and allowed rotations. The strip
height is the board's short side. OUT_DIR gets <name>.json per instance, the bytes that instances.sha256 lists.
"""
import json
import sys
import xml.etree.ElementTree as ET
from pathlib import Path


def convert(path: Path) -> dict:
    root = ET.parse(path).getroot()
    for element in root.iter():  # the files do not all declare the same namespace
        element.tag = element.tag.split("}")[-1]
    polygons = {p.get("id"): [(float(s.get("x0")), float(s.get("y0"))) for s in p.find("lines").findall("segment")]
                for p in root.find("polygons").findall("polygon")}
    problem = root.find("problem")
    board = polygons[problem.find("boards").find("piece").find("component").get("idPolygon")]
    xs, ys = [x for x, _ in board], [y for _, y in board]
    # poly2a to poly5a are stored at 100 times poly1a's scale (board 5000 x 4000), so their strip is 4000.
    height = min(max(xs) - min(xs), max(ys) - min(ys))
    items, angle_sets = [], set()
    for i, piece in enumerate(problem.find("lot").findall("piece")):
        angles = sorted({int(float(e.get("angle"))) % 360 for e in piece.find("orientation").findall("enumeration")})
        angle_sets.add(tuple(angles))
        (component,) = piece.findall("component")
        points = polygons[component.get("idPolygon")]
        low_x, low_y = min(x for x, _ in points), min(y for _, y in points)
        points = [[x - low_x, y - low_y] for x, y in points]
        twice_area = sum(x0 * y1 - x1 * y0 for (x0, y0), (x1, y1) in zip(points, points[1:] + points[:1]))
        if twice_area < 0:
            points.reverse()
        points.append(points[0])
        items.append({"id": i, "demand": int(piece.get("quantity")),
                      "orientation": {"rotation": {"mode": "discrete", "angles": angles}},
                      "shape": {"type": "simple_polygon", "data": points}})
    # Every program gets one rotation set per instance, as Sparrow's format allows.
    if len(angle_sets) != 1:
        raise SystemExit(f"{path.name}: pieces with different rotation sets {sorted(angle_sets)}")
    return {"name": path.stem, "items": items, "strip_height": height}


def main():
    source, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    for path in sorted(source.glob("*.xml")):
        instance = convert(path)
        (out / f"{path.stem}.json").write_text(json.dumps(instance, indent=1), encoding="utf-8", newline="\n")
        print(f"{path.stem:8} strip height {instance['strip_height']:g}, {len(instance['items'])} part types")


if __name__ == "__main__":
    main()
