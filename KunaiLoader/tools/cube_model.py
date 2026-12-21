"""Reduce the GameCube model for the menu. Optional offline step.

Source: "Gamecube" by lily_neko739, CC BY 4.0,
https://sketchfab.com/3d-models/gamecube-92dda0599e0b455287b1e817b89b8aa8

pip install numpy scipy networkx trimesh meshoptimizer
python3 tools/cube_model.py gamecube.glb assets/cube.bin
"""
from pathlib import Path
import re
import struct
import sys
import zlib

import meshoptimizer
import numpy as np
import trimesh

# Same order as in source/cube.c
SHELL, SEAM, PANEL, PORT, JEWEL, HANDLE, LOGO, BUTTON, LAMP = range(9)
# Part number in the source: material and triangles to keep (0 for all). The
# rest are printed letters, socket pins, memory cards and vent shafts.
PARTS = {0: (SHELL, 1700), 2: (HANDLE, 240), 3: (SHELL, 200), 4: (BUTTON, 60), 5: (JEWEL, 0),
         6: (JEWEL, 0), 10: (PANEL, 620), 11: (LAMP, 40), 13: (PORT, 120),
         25: (HANDLE, 0)}
UNITS = 16  # per millimeter
TOP, SIDE, FRONT = 54.6, 74.9, 72  # Faces of the shell


def weld(vertices, faces):
    mesh = trimesh.Trimesh(vertices, faces, process=False)
    mesh.merge_vertices(merge_tex=True, merge_norm=True, digits_vertex=2)
    mesh.update_faces(mesh.nondegenerate_faces() & mesh.unique_faces())
    mesh.remove_unreferenced_vertices()
    return mesh


def reduce(mesh, keep):
    vertices = mesh.vertices.astype("f4")
    indices = mesh.faces.astype("u4").ravel()
    result = np.zeros_like(indices)
    count = meshoptimizer.simplify(result, indices, vertices, target_index_count=keep * 3,
                                   target_error=.02)
    return weld(vertices, result[:count].reshape(-1, 3))


def cut_vents(mesh):
    """Remove the bars of the side and back vents. extras() replaces them."""
    points = mesh.vertices[mesh.faces]
    x, y, z = abs(points[..., 0]), points[..., 1], points[..., 2]
    sides = (x > 70) & (x < 75.5) & (y > -35.3) & (y < 33) & (z > -33.9) & (z < 32)
    back = (z < -60) & (z > -71.2) & (x < 56) & (y > -36) & (y < 8)
    mesh.update_faces(~(sides.all(axis=1) | back.all(axis=1)))
    return weld(mesh.vertices, mesh.faces)


def quad(corners, normal):
    mesh = trimesh.Trimesh(np.array(corners, float), [[0, 1, 2], [0, 2, 3]], process=False)
    if mesh.face_normals[0] @ normal < 0:
        mesh.faces = mesh.faces[:, ::-1]
    return mesh


def side(sign, x, z0, z1, y0, y1):
    x *= sign
    return quad([[x, y0, z0], [x, y0, z1], [x, y1, z1], [x, y1, z0]], [sign, 0, 0])


def back(x0, x1, y0, y1, z=-72.2):
    return quad([[x0, y0, z], [x1, y0, z], [x1, y1, z], [x0, y1, z]], [0, 0, -1])


def front(x0, x1, y0, y1, lift):
    # The panel leans back towards its lower edge.
    z0, z1 = np.interp([y0, y1], [-26, -22, -18, -14, -10],
                       [73.55, 74.08, 74.52, 74.92, 75.21]) + lift
    return quad([[x0, y0, z0], [x1, y0, z0], [x1, y1, z1], [x0, y1, z1]], [0, 0, 1])


def line(points, width=.9, height=54.95):
    """A flat line on the lid"""
    points = np.array(points, float)
    along = np.gradient(points, axis=0)
    across = np.stack([-along[:, 1], along[:, 0]], axis=1)
    across *= width / 2 / np.linalg.norm(across, axis=1, keepdims=True)
    for a, b, u, v in zip(points, points[1:], across, across[1:]):
        yield SEAM, quad([[x, height, z] for x, z in (a - u, a + u, b + v, b - v)], [0, 1, 0])


def edge(start, end, a, b, reach=2.4, lift=.15):
    """Shade the edge between two faces with normals a and b like a round one."""
    start, end, a, b = (np.array(v, float) for v in (start, end, a, b))
    middle = (a + b) / np.linalg.norm(a + b)
    for flat, other in ((a, b), (b, a)):
        offsets = (lift * (a + b), lift * (a + b), lift * flat - reach * other,
                   lift * flat - reach * other)
        mesh = quad(np.array([start, end, end, start]) + offsets, flat)
        mesh.metadata["normals"] = np.array([middle, middle, flat, flat])
        yield SHELL, mesh


def extras():
    """Vents, sockets, closed memory card slots, grooves and round edges"""
    outline = [(-56, -23), (-56, -10), (-56, 9), (-55.4, 22), (-54.4, 34), (-53.6, 39.6),
               (-47, 40.2), (-42.6, 45), (-41.6, 51), (-38, 53), (-20, 53.2), (0, 53.3)]
    yield from line(outline + [(-x, z) for x, z in outline[-2::-1]] + [(56, -71)])
    yield from line([(-56, -71), (-56, -38)])
    circle = np.linspace(0, 2 * np.pi, 19)
    for x, z, radius in ((-50.6, 47.6, 7.4), (50.6, 47.6, 7.4), (-51, -30.6, 8)):
        yield from line(np.stack([x + radius * np.cos(circle), z + radius * np.sin(circle)], axis=1),
                        .7)
    for sign in (-1, 1):
        x, z = sign * SIDE, sign * FRONT
        yield from edge([-SIDE, TOP, z], [SIDE, TOP, z], [0, 1, 0], [0, 0, sign])
        yield from edge([x, TOP, -FRONT], [x, TOP, FRONT], [0, 1, 0], [sign, 0, 0])
        for end in (-1, 1):
            yield from edge([x, -54, end * FRONT], [x, TOP, end * FRONT], [sign, 0, 0], [0, 0, end])
        # The seam above the base
        yield SEAM, side(sign, SIDE + .3, -FRONT - .3, FRONT + .3, -35.7, -34.9)
        yield SEAM, quad([[-SIDE - .3, -35.7, z + sign * .3], [SIDE + .3, -35.7, z + sign * .3],
                          [SIDE + .3, -34.9, z + sign * .3], [-SIDE - .3, -34.9, z + sign * .3]],
                         [0, 0, sign])
        yield SHELL, side(sign, SIDE + .05, -34, 32, -35.6, -28.8)
        yield PORT, side(sign, 75.1, -33.7, 31.5, -29, 32.6)
        for z in np.arange(-29.2, 30, 4.34):
            yield SHELL, side(sign, 75.2, z - .4, z + .4, -29, 32.6)
        for y in np.arange(-27.3, 32, 4.34):
            yield SHELL, side(sign, 75.25, -33.7, 31.5, y - .4, y + .4)
    yield SHELL, back(-57, 57, -36.5, 9, -71.7)
    for x in np.arange(-43.15, 8, 4.6):
        yield PORT, back(x - 1.35, x + 1.35, -34, -24)
    yield PORT, back(-43.7, -23.5, -21, -13.2)
    yield PORT, back(-11.4, 8.8, -21, -13.2)
    yield PORT, back(-55, -44.6, .9, 7.3)
    for x in (-25, 25):
        yield PORT, front(x - 19, x + 19, -24, -13.5, .25)
        yield PANEL, front(x - 18, x + 18, -23, -14.5, .4)


def logo(path, width=62, middle=-2.2, height=55.1):
    """Turn the bitmap into rectangles, merging rows with the same run."""
    data = bytes(int(v, 16) for v in re.findall(r"0x[0-9a-f]{2}", path.read_text()))
    bits = np.unpackbits(np.frombuffer(data, "u1")[:81 * 32].reshape(81, 32), axis=1)[:, :250]
    half = np.pad(bits, ((0, 1), (0, 0))).reshape(41, 2, 125, 2).sum(axis=(1, 3)) >= 2
    scale, running = width / 125, {}
    for row in range(42):
        line = np.pad(half[row], 1).astype(int) if row < 41 else np.zeros(127, int)
        edges = np.flatnonzero(np.diff(line)).tolist()
        runs = set(zip(edges[::2], edges[1::2]))
        for run in sorted(set(running) - runs):
            x0, x1 = ((v - 62.5) * scale for v in run)
            z0, z1 = (middle + (v - 20.5) * scale for v in (running.pop(run), row))
            yield LOGO, quad([[x0, height, z0], [x1, height, z0], [x1, height, z1],
                              [x0, height, z1]], [0, 1, 0])
        for run in runs - set(running):
            running[run] = row


def corners(mesh, crease=35):
    """Position and normal per triangle corner. Sharp edges stay sharp."""
    normals, areas = mesh.face_normals, mesh.area_faces
    around = [[] for _ in mesh.vertices]
    for number, face in enumerate(mesh.faces):
        for vertex in face:
            around[vertex].append(number)
    limit = np.cos(np.radians(crease))
    given = mesh.metadata.get("normals")
    for number, face in enumerate(mesh.faces):
        for vertex in face:
            near = [i for i in around[vertex] if normals[i] @ normals[number] >= limit]
            normal = (normals[near] * areas[near, None]).sum(axis=0) if given is None \
                else given[vertex]
            normal = np.round(normal / np.linalg.norm(normal) * 127).astype(int)
            position = np.round(mesh.vertices[vertex] * UNITS).astype(int)
            yield (*position.tolist(), *normal.tolist())


def pack(parts):
    """Vertices are deltas in the order of their first use. An index is 0 for
    the next new vertex, otherwise its distance to it. Zlib over byte planes."""
    counts, vertices, distances = [], [], []
    for material in range(9):
        known, count = {}, 0
        for _, mesh in (part for part in parts if part[0] == material):
            unique = {}
            order = np.array([unique.setdefault(corner, len(unique)) for corner in corners(mesh)],
                             "u4")
            meshoptimizer.optimize_vertex_cache(order, order.copy(), len(order), len(unique))
            table = list(unique)
            row = [table[i] for i in order]
            for i in range(0, len(row), 3):
                if len({corner[:3] for corner in row[i:i + 3]}) < 3:
                    continue  # Vanished by rounding
                count += 1
                for corner in row[i:i + 3]:
                    new = corner not in known
                    if new:
                        known[corner] = len(vertices)
                    distances.append(0 if new else len(vertices) - known[corner])
                    if new:
                        vertices.append(corner)
        counts.append(count)
    table = np.array(vertices)
    table[:, :3] = np.diff(table[:, :3], axis=0, prepend=0)
    distances = np.array(distances)
    planes = [struct.pack(">10H", len(vertices), *counts)]
    for column in (*table[:, :3].T, distances):
        planes += [bytes((column >> 8 & 255).tolist()), bytes((column & 255).tolist())]
    planes += [bytes((column & 255).tolist()) for column in table[:, 3:].T]
    raw = b"".join(planes)
    packed = zlib.compress(raw, 9)
    print(f"{sum(counts)} triangles {counts}, {len(vertices)} vertices,",
          f"{len(raw)} bytes packed to {len(packed)}")
    return packed


def main(source, target):
    scene = trimesh.load(source)
    parts = []
    for node in scene.graph.nodes_geometry:
        transform, name = scene.graph[node]
        number = int(name.split("_")[1])
        if number not in PARTS:
            continue
        material, keep = PARTS[number]
        mesh = scene.geometry[name].copy()
        mesh.apply_transform(transform)
        mesh = weld(mesh.vertices * 1000, mesh.faces)
        if number == 0:
            mesh = cut_vents(mesh)
            # The lips below the side vents stand out too far.
            x = mesh.vertices[:, 0]
            mesh.vertices[:, 0] = np.sign(x) * np.minimum(abs(x), SIDE + (abs(x) - SIDE) * .3)
        if number in (4, 11):
            mesh.vertices[:, 1] += .5  # The power button and lamp clear the lid.
        before = len(mesh.faces)
        if keep and keep < before:
            mesh = reduce(mesh, keep)
        print(f"part {number:2}: {before:6} -> {len(mesh.faces):5} triangles")
        parts.append((material, mesh))
    parts += extras()
    parts += logo(Path(__file__).parent.parent / "source/gfx/kunai_logo.h")
    Path(target).write_bytes(pack(parts))


if __name__ == "__main__":
    main(*sys.argv[1:])
