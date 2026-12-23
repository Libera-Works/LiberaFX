@tool
extends RefCounted
## #381: asks the user what to do when the record of an import cannot be read (docs/design/shared-libraries.md §5.4). One
## dialog for all effects whose import stopped for it, once no import runs. "Make it again" is liberafx_record_repair.gd;
## "Later" changes nothing, because the likely cause is a merge conflict, and version control brings the file back.
## Without a window nobody is asked: the error of the import is all.

const Record := preload("liberafx_import_record.gd")
const Repair := preload("liberafx_record_repair.gd")
const NAME := "LiberaFxRecordDialog" # Tests find it by this.
## Godot with --import quits in the first frame after its imports: not a dialog in the middle of that.
const QUIET_FRAMES := 10

const TEXTS := {
	"one": ["The file that manages %s is broken. Make it again?", "%s を管理するファイルが壊れています。作り直しますか？"],
	"several": ["The files that manage these effects are broken. Make them again?\n%s", "次のエフェクトを管理するファイルが壊れています。作り直しますか？\n%s"],
	"about": ["LIBERA FX looks in the project for the libraries and textures that belong to the effect, and goes on using them. It deletes nothing.\nIf you can get the file back from version control, choose Later, and import the effect again after that.",
		"LIBERA FX は、エフェクトのライブラリとテクスチャーをプロジェクトの中から探して、そのまま使います。何も削除しません。\nバージョン管理からファイルを元に戻せるときは「あとで」を選び、戻してからエフェクトをインポートし直してください。"],
	"yes": ["Make it again", "作り直す"],
	"later": ["Later", "あとで"],
	"undecided": ["LIBERA FX does not know which of these files to use, so it changed nothing for the effects below.\nKeep one file of each group, delete the others, and import the effect again.",
		"どのファイルを使えばよいか決められないため、次のエフェクトには何も変更していません。\nそれぞれ 1 つだけ残して他を削除し、エフェクトをインポートし直してください。"],
	"twice": ["%s: these files are all '%s':", "%s：次のファイルはどれも「%s」です："],
	"ok": ["OK", "OK"],
}

var _dialog: AcceptDialog
var _agreed: Array = []
var _quiet := 0


## The language of the editor, as the user set it in the Editor Settings.
static func words(key: String) -> String:
	return TEXTS[key][1 if TranslationServer.get_tool_locale().begins_with("ja") else 0]


## Called by the plugin in each frame, not deferred: the progress window of an import does not work in a deferred call.
func tick(busy: bool) -> void:
	if (Record.stopped.is_empty() and _agreed.is_empty()) or is_instance_valid(_dialog):
		return
	if DisplayServer.get_name() == "headless":
		Record.stopped.clear()
		return
	_quiet = 0 if busy else _quiet + 1
	if _quiet <= QUIET_FRAMES:
		return
	_quiet = 0
	if _agreed.is_empty():
		_ask()
	else:
		_make_again()


func close() -> void:
	if is_instance_valid(_dialog):
		_dialog.queue_free()
	_dialog = null


func _ask() -> void:
	# One that was repaired or deleted in the meantime needs no question.
	var sources: Array = Record.stopped.keys().filter(func(source: String) -> bool:
		return FileAccess.file_exists(source) and not Record.readable(source))
	Record.stopped.clear()
	if sources.is_empty():
		return
	sources.sort()
	var question := words("one") % sources[0].get_file() if sources.size() == 1 else words("several") % "\n".join(sources)
	var dialog := ConfirmationDialog.new()
	dialog.cancel_button_text = words("later")
	dialog.confirmed.connect(func() -> void: _agreed = sources)
	_show(dialog, question + "\n\n" + words("about"), words("yes"))


func _make_again() -> void:
	var sources := _agreed
	_agreed = []
	var project := Repair.files_of_project()
	var again := PackedStringArray()
	var said := PackedStringArray()
	for source: String in sources:
		var result := Repair.make_again(source, project)
		if result["done"]:
			again.append(source)
		for each: Dictionary in result["undecided"]:
			said.append(words("twice") % [source.get_file(), each["name"]] + "\n" + "\n".join(each["files"]))
	if not said.is_empty():
		_show(AcceptDialog.new(), words("undecided") + "\n\n" + "\n\n".join(said), words("ok"))
	if not again.is_empty():
		EditorInterface.get_resource_filesystem().reimport_files(again)


# Not exclusive: another dialog of the editor may be open.
func _show(dialog: AcceptDialog, text: String, ok: String) -> void:
	_dialog = dialog
	dialog.name = NAME
	dialog.title = "LIBERA FX"
	dialog.exclusive = false
	dialog.dialog_text = text
	dialog.dialog_autowrap = true
	dialog.ok_button_text = ok
	dialog.confirmed.connect(close)
	dialog.canceled.connect(close)
	# Its width first: the height of a wrapped text follows from it.
	dialog.get_label().custom_minimum_size.x = 600 * EditorInterface.get_editor_scale()
	EditorInterface.get_base_control().add_child(dialog)
	dialog.popup_centered()
