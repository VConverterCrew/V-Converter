package com.vconvertercrew.vconverter.desktop

import androidx.compose.runtime.getValue
import androidx.compose.ui.graphics.toComposeImageBitmap
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import com.vconvertercrew.vconverter.convert.mod.ModCancel
import com.vconvertercrew.vconverter.convert.mod.ModCancelledException
import com.vconvertercrew.vconverter.convert.mod.ModConversionResult
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import com.vconvertercrew.vconverter.launcher.FunkinGame
import com.vconvertercrew.vconverter.launcher.FunkinInstall
import com.vconvertercrew.vconverter.launcher.FunkinLaunchException
import com.vconvertercrew.vconverter.launcher.LaunchGame
import com.vconvertercrew.vconverter.launcher.NativeLauncher

enum class EditorTool(val title: String, val accent: androidx.compose.ui.graphics.Color, val hint: String) {
    CHART(
        "Chart Editor", Palette.Down,
        "Start a song or open any chart, then click the lanes to place notes. Space plays, the mouse wheel scrolls by the snap, Ctrl+Z / Ctrl+Y undo and redo, Q / E change a hold, Delete removes the selection. The lane on the right holds events and the mini-map jumps around the song."
    ),
    STAGE(
        "Stage Editor", Palette.Up,
        "Open a stage or start from your images. Click a prop or a character to select it and drag it to move it; dragging elsewhere moves the view and the wheel zooms. The arrow keys nudge the selection (Shift for 10), Delete removes a prop, Ctrl+D duplicates, Ctrl+Z / Ctrl+Y undo and redo."
    ),
    CHARACTER(
        "Character Editor", Palette.Left,
        "Open a character or a spritesheet, then drag the sprite to fix the offsets of each animation. Space plays, the arrow keys move the offset (Shift for 10), W / S pick the animation, Ctrl+Z / Ctrl+Y undo and redo, the mouse wheel zooms."
    ),
    PLAYTEST(
        "PlayTest", Palette.Up,
        "Play any song of a mod, a converter's result or the Chart Editor's chart with its stage and characters, with botplay, and get a report of what is broken."
    ),
    ONLINE(
        "Online", Palette.Pink,
        "Browse and download mods shared on the V-Converter server, share your own, and see new versions and announcements. Set the server address in the options (the gear)."
    ),
    WEEK(
        "Week Editor", Palette.Right,
        "Open a week or start a new one. Click a menu character in the story menu preview and drag it to move it; the arrow keys nudge it (Shift for 10), Enter plays the confirm animation, Left / Right change the difficulty shown, Ctrl+Z / Ctrl+Y undo and redo."
    ),
    MOD_GEN(
        "New Mod", Palette.Pink,
        "Make a ready V-Slice mod folder: _polymod_meta.json, an icon and a starter module script."
    ),
    SCRIPT_GEN(
        "New Script", Palette.Lavender,
        "Make a ready-to-edit .hxc class for V-Slice: module, song, stage, character, song event or note kind."
    ),
    XML(
        "XML Editor", Palette.Lavender,
        "Turn .png frames into a spritesheet with its Sparrow .xml, or make the .xml for one image that already holds every frame. W / S pick the animation, A / D the frame, Space plays, Enter generates."
    )
}

class AppState(private val scope: CoroutineScope) {
    var direction by mutableStateOf(Direction.PSYCH_TO_VSLICE)
    var tab by mutableStateOf(Tab.MOD)
    var lastOutput by mutableStateOf<File?>(null)
    var lastMod by mutableStateOf<File?>(null)
    var lastGame by mutableStateOf<LaunchGame?>(null)
    var tool by mutableStateOf<EditorTool?>(null)
    val editor = DesktopEditor(scope)
    val characterEditor = DesktopCharacterEditor(scope)
    val stageEditor = DesktopStageEditor(scope)
    val weekEditor = DesktopWeekEditor(scope)
    val modGen = com.vconvertercrew.vconverter.views.converter.ModGenForm()
    val scriptGen = com.vconvertercrew.vconverter.views.converter.ScriptGenForm()
    val modGenRun = com.vconvertercrew.vconverter.views.converter.GeneratorRun()
    val scriptGenRun = com.vconvertercrew.vconverter.views.converter.GeneratorRun()
    val xmlEditor = com.vconvertercrew.vconverter.views.editor.XmlEditorState(scope) { bytes -> org.jetbrains.skia.Image.makeFromEncoded(bytes).toComposeImageBitmap() }
    val online = com.vconvertercrew.vconverter.views.online.OnlineState(scope)
    val playtest = DesktopPlayTest(scope)

    fun playTestFiles(files: List<Pair<String, ByteArray>>, label: String) {
        playtest.state.open(files, label)
        tool = EditorTool.PLAYTEST
    }

    fun playTestChart(document: com.vconvertercrew.vconverter.tools.editor.ChartDocument, audio: List<com.vconvertercrew.vconverter.tools.editor.EditorAudio>) {
        if (editor.editor.playing) editor.editor.togglePlay()
        playtest.state.useChart(document, audio, "Chart Editor · ${document.meta.songName.ifBlank { document.id }}")
        tool = EditorTool.PLAYTEST
    }

    private val mods = Direction.entries.associateWith { ModTabState(it) }
    private val tabs = HashMap<Pair<Direction, Tab>, FileTabState>()

    fun mod(): ModTabState = mods.getValue(direction)

    fun files(): FileTabState = tabs.getOrPut(direction to tab) { FileTabState(Workspace.converter(direction, tab)) }

    fun selectSource(engine: Engine) {
        if (engine != direction.from) direction = Direction.from(engine)
    }

    fun selectTarget(engine: Engine) {
        direction = direction.retarget(engine)
    }

    fun swap() {
        direction.swapped()?.let { direction = it }
    }

    fun drop(list: List<File>) {
        if (list.isEmpty()) return
        when (tool) {
            EditorTool.CHART -> editor.open(list)
            EditorTool.CHARACTER -> characterEditor.open(list)
            EditorTool.STAGE -> stageEditor.open(list)
            EditorTool.WEEK -> weekEditor.open(list)
            EditorTool.ONLINE -> Unit
            EditorTool.XML -> xmlEditor.addFrames(list.filter { it.isFile }.map { it.name to it.readBytes() })
            EditorTool.PLAYTEST -> playtest.open(list)
            EditorTool.MOD_GEN -> list.firstOrNull { it.name.endsWith(".png", ignoreCase = true) }?.let { file -> modGen.update { it.copy(icon = com.vconvertercrew.vconverter.views.converter.GeneratorMenus.pickedIcon(file.name, file.readBytes())) } }
            EditorTool.SCRIPT_GEN -> Unit
            null -> if (tab == Tab.MOD) openMod(list.first()) else addFiles(list)
        }
    }

    fun openMod(source: File) {
        val state = mod()
        if (state.busy) return
        state.busy = true
        state.status = null
        scope.launch {
            try {
                val loaded = withContext(Dispatchers.IO) { LoadedMod.open(source, state.direction) { state.progress = it } }
                state.accept(loaded, source)
            } catch (e: Exception) {
                state.status = Status.Error(e.message ?: "Could not open ${source.name}.")
            } finally {
                state.progress = null
                state.busy = false
            }
        }
    }

    fun convertMod(zip: Boolean) {
        val state = mod()
        val loaded = state.mod ?: return
        if (state.busy) return
        val target = if (zip) {
            Dialogs.saveFile("Save the converted mod", com.vconvertercrew.vconverter.engines.vslice.VSlicePreview.modFileName("${state.folderName}-${state.suffix}.zip", state.direction.to.key == "vslice")) ?: return
        } else {
            val parent = Dialogs.chooseFolder("Choose the ${state.direction.to.title} mods folder") ?: return
            File(parent, state.folderName)
        }
        val info = state.info()
        state.busy = true
        state.report = null
        state.status = null
        val cancel = ModCancel()
        state.cancel = cancel
        state.cancelling = false
        scope.launch {
            try {
                val result: ModConversionResult = withContext(Dispatchers.IO) {
                    var converted: ModConversionResult? = null
                    if (zip) Workspace.writeZip(target, state.folderName) { writer -> converted = loaded.run(writer, info, cancel, false) { state.progress = it } }
                    else Workspace.writeFolder(target) { writer -> converted = loaded.run(writer, info, cancel, true) { state.progress = it } }
                    converted ?: throw IllegalStateException("The conversion did not run.")
                }
                state.report = result.report
                state.status = Status.Success("Done! Wrote ${result.filesWritten} files to ${target.absolutePath}")
                lastOutput = target
                lastGame = LaunchGame.forEngine(state.direction.to.key)
                lastMod = if (lastGame != null) target else null
            } catch (e: Exception) {
                if (zip) target.delete()
                state.status = if (e is ModCancelledException) Status.Info(if (zip) "Conversion cancelled. The zip was removed." else "Conversion cancelled. Files written before cancelling were kept in ${target.absolutePath}.") else Status.Error(e.message ?: "The conversion stopped.")
            } finally {
                state.progress = null
                state.cancel = null
                state.cancelling = false
                state.busy = false
            }
        }
    }

    fun addFiles(list: List<File>) {
        val state = files()
        if (state.busy || list.isEmpty()) return
        state.busy = true
        scope.launch {
            try {
                withContext(Dispatchers.IO) { state.add(list) }
            } catch (e: Exception) {
                state.status = Status.Error(e.message ?: "Could not read the files.")
            } finally {
                state.busy = false
            }
        }
    }

    fun convertFiles() {
        val state = files()
        if (state.busy) return
        state.busy = true
        scope.launch {
            try {
                withContext(Dispatchers.Default) { state.convert() }
            } catch (e: Exception) {
                state.output = null
                state.status = Status.Error(e.message ?: "Conversion failed.")
            } finally {
                state.busy = false
            }
        }
    }

    fun saveFiles(zip: Boolean) {
        val state = files()
        val output = state.output ?: return
        if (state.busy) return
        val target = if (zip) Dialogs.saveFile("Save the converted files", state.converter.downloadName()) ?: return
        else Dialogs.chooseFolder("Choose the ${direction.to.title} mod folder to write into") ?: return
        state.busy = true
        scope.launch {
            try {
                withContext(Dispatchers.IO) {
                    val vslice = direction.to == Engine.VSLICE || direction.to == Engine.LUASLICE
                    if (zip) Workspace.writeZip(target, "", vslice) { writer -> output.files.forEach { it.writeTo(writer) } }
                    else Workspace.writeFolder(target, vslice) { writer -> output.files.forEach { it.writeTo(writer) } }
                }
                state.status = Status.Success("Saved ${output.files.size} file(s) to ${target.absolutePath}")
                lastOutput = target
                lastGame = LaunchGame.forEngine(direction.to.key)
                lastMod = if (lastGame != null) target else null
            } catch (e: Exception) {
                state.status = Status.Error(e.message ?: "Could not save the files.")
            } finally {
                state.busy = false
            }
        }
    }

    fun saveGenerated(run: com.vconvertercrew.vconverter.views.converter.GeneratorRun, output: com.vconvertercrew.vconverter.convert.ConvertedOutput, zip: Boolean, name: String, prefix: String) {
        if (run.busy) return
        val target = if (zip) Dialogs.saveFile("Save the generated files", name) ?: return
        else Dialogs.chooseFolder("Choose the folder to write the files into") ?: return
        run.busy = true
        scope.launch {
            try {
                withContext(Dispatchers.IO) {
                    if (zip) Workspace.writeZip(target, prefix, true) { writer -> output.files.forEach { it.writeTo(writer) } }
                    else Workspace.writeFolder(target, true) { writer -> output.files.forEach { it.writeTo(writer) } }
                }
                run.report("Saved ${output.files.size} file(s) to ${target.absolutePath}", false)
                lastOutput = target
            } catch (e: Exception) {
                run.report(e.message ?: "Could not save the files.", true)
            } finally {
                run.busy = false
            }
        }
    }

    private fun openDownload(game: LaunchGame): Boolean {
        val link = game.downloadFor(com.vconvertercrew.vconverter.launcher.LaunchDevice.desktop())
        return runCatching {
            if (java.awt.Desktop.isDesktopSupported() && java.awt.Desktop.getDesktop().isSupported(java.awt.Desktop.Action.BROWSE)) {
                java.awt.Desktop.getDesktop().browse(java.net.URI(link))
                true
            } else {
                val os = System.getProperty("os.name").orEmpty().lowercase()
                val command = when {
                    os.contains("win") -> listOf("rundll32", "url.dll,FileProtocolHandler", link)
                    os.contains("mac") -> listOf("open", link)
                    else -> listOf("xdg-open", link)
                }
                ProcessBuilder(command).start()
                true
            }
        }.getOrDefault(false)
    }

    fun testInGame(report: (Status) -> Unit) {
        val output = lastMod ?: return
        val target = lastGame ?: return
        if (!FunkinGame.available) {
            report(Status.Error("V-Launcher could not be loaded: ${NativeLauncher.loadError ?: "unknown error"}."))
            return
        }
        scope.launch {
            try {
                val found = withContext(Dispatchers.IO) { FunkinGame.findFirst(target, AppSettings.gamePath(target)) }
                if (found == null) {
                    val opened = withContext(Dispatchers.IO) { openDownload(target) }
                    val link = target.downloadFor(com.vconvertercrew.vconverter.launcher.LaunchDevice.desktop())
                    report(Status.Info(
                        (if (opened) "${target.title} isn't installed, so its download page was opened ($link)." else "${target.title} isn't installed. Download it from $link.") +
                            " If it's already in another folder, pick it in Options → Preferences → ${target.title} Game."
                    ))
                    return@launch
                }
                AppSettings.updateGamePath(target, found.executable.path)
                report(Status.Info("Installing the mod into ${found.mods.path}…"))
                val installed = withContext(Dispatchers.IO) {
                    FunkinGame.install(found, output, output.nameWithoutExtension.ifBlank { "converted-mod" }).also { FunkinGame.launch(found) }
                }
                val copied = if (installed.copied < installed.files) " (${installed.copied} changed, the rest were already there)" else ""
                report(Status.Success("Installed ${installed.files} file(s)$copied into ${installed.folder.path} and opened ${target.title}. ${target.turnOn}"))
            } catch (e: Exception) {
                report(Status.Error(e.message ?: "Could not open ${target.title}."))
            }
        }
    }
}
