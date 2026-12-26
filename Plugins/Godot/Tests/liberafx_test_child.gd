extends RefCounted
## Starts another Godot for a smoke, waits for it and always writes how it ended (#569): a child that dies without a word leaves only its exit code.
## Use: load("res://liberafx_test_child.gd").run(arguments, output); as OS.execute it returns the exit code and appends what the child wrote.
## run-godot-smokes.py reads the line "ENDED child" and names the crash.


static func run(arguments: Array, output: Array) -> int:
	var code := OS.execute(OS.get_executable_path(), PackedStringArray(arguments), output, true)
	print("ENDED child: exit %d (0x%08X): %s" % [code, code & 0xFFFFFFFF, " ".join(PackedStringArray(arguments))])
	return code
