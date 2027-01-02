# The renderer of docs/site/project-renderers.md, which shows this code: Tools/Test-DocumentationLinks.py compares them.
extends LiberaRenderer

var items: Array[MeshInstance3D] = []

func _begin(setup: LiberaRendererSetup) -> void:
	for index in 64:
		var item := MeshInstance3D.new()
		item.mesh = SphereMesh.new()
		item.material_override = setup.get_material()
		setup.get_parent().add_child(item)
		items.append(item)

func _draw(frame: LiberaRendererFrame) -> void:
	var places: PackedVector3Array = frame.get_column("position")
	for index in items.size():
		items[index].visible = index < places.size()
		if index < places.size():
			items[index].position = places[index]
