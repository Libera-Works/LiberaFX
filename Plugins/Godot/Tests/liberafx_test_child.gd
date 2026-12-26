extends RefCounted
## Starts another Godot for a smoke, waits for it and always writes how it ended (#569): a child that dies without a word leaves only its exit code.
## Use: load("res://liberafx_test_child.gd").run(arguments, output); as OS.execute it returns the exit code and appends what the child wrote.
## run-godot-smokes.py reads the line "ENDED child" and names the crash.
## Godot itself crashes while it quits the first import of a project that has no .godot (#243). The line says so, and it is no finding.


static func run(arguments: Array, output: Array) -> int:
	var at := arguments.find("--path")
	var project: String = arguments[at + 1] if at >= 0 and at + 1 < arguments.size() else ""
	var first_import := "--import" in arguments and project != "" and not DirAccess.dir_exists_absolute(project.path_join(".godot"))
	var code := OS.execute(OS.get_executable_path(), PackedStringArray(arguments), output, true)
	var known := " (known, #243: Godot crashes when it quits the first import)" if first_import and code != 0 else ""
	print("ENDED child: exit %d (0x%08X)%s: %s" % [code, code & 0xFFFFFFFF, known, " ".join(PackedStringArray(arguments))])
	return code
