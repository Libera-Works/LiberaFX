# Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
# GPU particles with every row (docs/design/particle-layout.md): what a readback for a smoke gives, and an event copy. Load it
# with preload("res://gpu_particles.generated.gd").
extends RefCounted

const STRIDE := 64
# The layout word of such particles, for a buffer a smoke fills itself.
const LAYOUT := 196


static func count(bytes: PackedByteArray) -> int:
	return bytes.size() / STRIDE


# A dead particle has a Lifetime of 0.
const OFFSETS := {
	"Position": 0,
	"Velocity": 32,
	"Color": 48,
	"Size": 24,
	"Rotation": 44,
	"Age": 12,
	"Lifetime": 16,
	"Seed": 20,
}


static func position(bytes: PackedByteArray, index: int) -> Vector3:
	return Vector3(bytes.decode_float(index * STRIDE + 0), bytes.decode_float(index * STRIDE + 4), bytes.decode_float(index * STRIDE + 8))


static func velocity(bytes: PackedByteArray, index: int) -> Vector3:
	return Vector3(bytes.decode_float(index * STRIDE + 32), bytes.decode_float(index * STRIDE + 36), bytes.decode_float(index * STRIDE + 40))


static func color(bytes: PackedByteArray, index: int) -> Vector4:
	return Vector4(bytes.decode_float(index * STRIDE + 48), bytes.decode_float(index * STRIDE + 52), bytes.decode_float(index * STRIDE + 56), bytes.decode_float(index * STRIDE + 60))


static func size(bytes: PackedByteArray, index: int) -> Vector2:
	return Vector2(bytes.decode_float(index * STRIDE + 24), bytes.decode_float(index * STRIDE + 28))


static func rotation(bytes: PackedByteArray, index: int) -> float:
	return bytes.decode_float(index * STRIDE + 44)


static func age(bytes: PackedByteArray, index: int) -> float:
	return bytes.decode_float(index * STRIDE + 12)


static func lifetime(bytes: PackedByteArray, index: int) -> float:
	return bytes.decode_float(index * STRIDE + 16)


static func alive(bytes: PackedByteArray, index: int) -> bool:
	return lifetime(bytes, index) > 0.0


static func seed(bytes: PackedByteArray, index: int) -> int:
	return bytes.decode_u32(index * STRIDE + 20)
