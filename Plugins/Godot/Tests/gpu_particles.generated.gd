# Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
# A buffer of GPU particles that a smoke has read back (docs/design/particle-layout.md). Load it with
# preload("res://gpu_particles.generated.gd").
extends RefCounted

const STRIDE := 80


static func count(bytes: PackedByteArray) -> int:
	return bytes.size() / STRIDE


# For a particle buffer a smoke fills itself.
const OFFSETS := {
	"Position": 0,
	"Velocity": 16,
	"Color": 32,
	"Size": 48,
	"Rotation": 56,
	"Age": 12,
	"Lifetime": 28,
	"Alive": 68,
	"Seed": 64,
	"Custom0": 60,
	"Custom1": 72,
	"Custom2": 76,
}


static func position(bytes: PackedByteArray, index: int) -> Vector3:
	return Vector3(bytes.decode_float(index * STRIDE + 0), bytes.decode_float(index * STRIDE + 4), bytes.decode_float(index * STRIDE + 8))


static func velocity(bytes: PackedByteArray, index: int) -> Vector3:
	return Vector3(bytes.decode_float(index * STRIDE + 16), bytes.decode_float(index * STRIDE + 20), bytes.decode_float(index * STRIDE + 24))


static func color(bytes: PackedByteArray, index: int) -> Vector4:
	return Vector4(bytes.decode_float(index * STRIDE + 32), bytes.decode_float(index * STRIDE + 36), bytes.decode_float(index * STRIDE + 40), bytes.decode_float(index * STRIDE + 44))


static func size(bytes: PackedByteArray, index: int) -> Vector2:
	return Vector2(bytes.decode_float(index * STRIDE + 48), bytes.decode_float(index * STRIDE + 52))


static func rotation(bytes: PackedByteArray, index: int) -> float:
	return bytes.decode_float(index * STRIDE + 56)


static func age(bytes: PackedByteArray, index: int) -> float:
	return bytes.decode_float(index * STRIDE + 12)


static func lifetime(bytes: PackedByteArray, index: int) -> float:
	return bytes.decode_float(index * STRIDE + 28)


static func alive(bytes: PackedByteArray, index: int) -> bool:
	return bytes.decode_u32(index * STRIDE + 68) != 0


static func seed(bytes: PackedByteArray, index: int) -> int:
	return bytes.decode_u32(index * STRIDE + 64)


static func custom0(bytes: PackedByteArray, index: int) -> float:
	return bytes.decode_float(index * STRIDE + 60)


static func custom1(bytes: PackedByteArray, index: int) -> float:
	return bytes.decode_float(index * STRIDE + 72)


static func custom2(bytes: PackedByteArray, index: int) -> float:
	return bytes.decode_float(index * STRIDE + 76)
