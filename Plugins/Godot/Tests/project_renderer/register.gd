# The renderer of docs/site/project-renderers.md, which shows this code: Tools/Test-DocumentationLinks.py compares them.
extends Node

func _enter_tree() -> void:
	LiberaRenderers.register("studio.renderers.fx/Rings", "7d0a3c52-5b1e-4c55-9a0e-3f6f2b8f4a11", preload("res://rings.gd").new)
