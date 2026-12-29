package com.vconvertercrew.vconverter.engines.vslice

class PreviewScript(val text: String, val changes: List<String>, val blocked: List<String>)

object VSlicePreviewScripts {
    private val dialogueClass = Regex("\\bextends\\s+(?:[A-Za-z_][\\w]*\\.)*(?:Scripted)?(?:Conversation|DialogueBox|Speaker)\\b")
    private val openUrl = Regex("\\b(?:flixel\\.)?FlxG\\.openURL\\s*\\(")
    private val renamed = listOf(
        "onDialogueStart" to "onCutsceneStart",
        "onDialogueSkip" to "onCutsceneSkip",
        "onDialogueEnd" to "onCutsceneEnd"
    )
    private val blockedApis = listOf(
        "sys.Http" to Regex("\\bsys\\.Http\\b"),
        "lime.net" to Regex("\\blime\\.net\\."),
        "openfl.net" to Regex("\\bopenfl\\.net\\."),
        "FlxSave (use Save.instance.getModOptions() and setModOptions())" to Regex("\\bFlxSave\\b"),
        "FlxG.save (use Save.instance.getModOptions() and setModOptions())" to Regex("\\bFlxG\\.save\\b"),
        "funkin.save.SaveSystem" to Regex("\\bSaveSystem\\b"),
        "Save.system, Save.load and Save.clearData" to Regex("\\bSave\\.(?:system|load|clearData)\\b"),
        "hxvlc (use FunkinVideoSprite)" to Regex("\\bhxvlc\\.(?!flixel\\.FlxVideoSprite\\b)"),
        "fromFile and loadFromFile" to Regex("\\.(?:fromFiles?|loadFromFiles?)\\s*\\("),
        "funkin.modding.install" to Regex("\\bfunkin\\.modding\\.install\\."),
        "funkin.util.protocol" to Regex("\\bfunkin\\.util\\.protocol\\.")
    )

    fun isDialogue(text: String): Boolean = dialogueClass.containsMatchIn(text)

    fun toPreview(source: String): PreviewScript {
        val changes = ArrayList<String>()
        var text = source
        if (isDialogue(text)) renamed.forEach { (old, new) ->
            val next = rename(text, old, new, "DialogueScriptEvent", "CutsceneScriptEvent")
            if (next != text) {
                text = next
                changes += "$old became $new"
            }
        }
        if (Regex("\\bCutsceneScriptEvent\\b").containsMatchIn(text)) text = import(text, "funkin.modding.events.CutsceneScriptEvent", "CutsceneScriptEvent")
        if (openUrl.containsMatchIn(text)) {
            text = import(openUrl.replace(text, "WindowUtil.openURL("), "funkin.util.WindowUtil", "WindowUtil")
            changes += "FlxG.openURL became WindowUtil.openURL"
        }
        val code = stripComments(text)
        return PreviewScript(text, changes, blockedApis.filter { it.second.containsMatchIn(code) }.map { it.first })
    }

    fun toStable(source: String): String {
        if (!isDialogue(source)) return source
        return renamed.fold(source) { text, (old, new) -> rename(text, new, old, "CutsceneScriptEvent", "DialogueScriptEvent") }
    }

    private fun rename(text: String, from: String, to: String, fromEvent: String, toEvent: String): String {
        val typed = Regex("(\\bfunction\\s+)$from(\\s*\\(\\s*\\??\\w+\\s*:\\s*)$fromEvent\\b").replace(text) { "${it.groupValues[1]}$to${it.groupValues[2]}$toEvent" }
        return Regex("(\\bfunction\\s+|\\bsuper\\s*\\.\\s*|\\bthis\\s*\\.\\s*)$from\\b").replace(typed) { it.groupValues[1] + to }
    }

    private fun import(text: String, path: String, name: String): String {
        if (Regex("(?m)^\\s*import\\s+[\\w.]*\\b$name\\s*;").containsMatchIn(text)) return text
        val line = "import $path;\n"
        val pack = Regex("(?m)^\\s*package\\b[^;]*;[ \\t]*\\n?").find(text)
        return if (pack == null) line + text else text.substring(0, pack.range.last + 1) + line + text.substring(pack.range.last + 1)
    }

    private fun stripComments(text: String): String {
        val out = StringBuilder(text.length)
        var i = 0
        var quote = '\u0000'
        while (i < text.length) {
            val c = text[i]
            if (quote != '\u0000') {
                out.append(c)
                if (c == '\\' && i + 1 < text.length) out.append(text[++i]) else if (c == quote) quote = '\u0000'
                i++
            } else if (c == '/' && i + 1 < text.length && text[i + 1] == '/') {
                while (i < text.length && text[i] != '\n') i++
            } else if (c == '/' && i + 1 < text.length && text[i + 1] == '*') {
                i = text.indexOf("*/", i + 2).let { if (it < 0) text.length else it + 2 }
            } else {
                if (c == '"' || c == '\'') quote = c
                out.append(c)
                i++
            }
        }
        return out.toString()
    }
}
