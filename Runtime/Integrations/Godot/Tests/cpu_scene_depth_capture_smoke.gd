extends "res://cpu_scene_depth_smoke.gd"

# #175: cpu_scene_depth_smoke with the real camera depth (a floor quad seen from 10 m above, read back by the
# capture effect's small copy) instead of an injected image.


func wants_capture() -> bool:
	return true
