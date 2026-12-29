package com.vconvertercrew.vconverter.engines.vslice

import com.vconvertercrew.vconverter.core.ReportBuilder
import com.vconvertercrew.vconverter.json.JSONArray
import com.vconvertercrew.vconverter.json.JSONObject
import com.vconvertercrew.vconverter.convert.mod.ModConversionResult
import com.vconvertercrew.vconverter.convert.mod.ModFiles
import com.vconvertercrew.vconverter.convert.mod.ModWriter
import com.vconvertercrew.vconverter.platform.ByteArrayInputStream
import com.vconvertercrew.vconverter.platform.InputStream

object VSlicePreview {
    const val LABEL = "Preview (Public PlayTest)"
    const val PREVIEW = 5
    const val API_VERSION = "0.8.7"
    const val METADATA_VERSION = "2.2.9"
    const val MOD_EXTENSION = "fnfmod"
    const val OPTION = "V-Slice Preview"
    const val DESCRIPTION = "V-Slice output targets Preview $PREVIEW of the Public PlayTest: its folder layout, its data and script changes, and mods saved as .fnfmod. Off keeps the 0.7 layout."

    val archives: Set<String> = setOf("zip", "rar", "7z", MOD_EXTENSION, "fnfchar", "fnfs")

    var enabled: Boolean = false

    private val imageExtensions = listOf("png", "xml", "txt", "json")
    private val audioExtensions = setOf("ogg", "mp3", "wav")

    fun <T> write(target: ModWriter, vslice: Boolean, block: (ModWriter) -> T): T {
        if (!vslice || !enabled) return block(target)
        val writer = PreviewModWriter(target)
        val result = block(writer)
        writer.finish()
        return result
    }

    fun convert(target: ModWriter, vslice: Boolean, block: (ModWriter) -> ModConversionResult): ModConversionResult {
        if (!vslice || !enabled) return block(target)
        val writer = PreviewModWriter(target)
        val result = block(writer)
        val notes = writer.finish()
        val report = ReportBuilder()
        report.section("V-Slice $LABEL", notes)
        return ModConversionResult(result.filesWritten, result.report + report.build())
    }

    fun modFileName(name: String, vslice: Boolean): String =
        if (vslice && enabled) "${name.removeSuffix(".zip")}.$MOD_EXTENSION" else name

    fun isPreview(paths: Collection<String>): Boolean = previewRoot(paths) != null

    fun previewRoot(paths: Collection<String>): String? {
        val clean = paths.map { norm(it) }
        val markers = listOf("gameplay/songs/", "gameplay/characters/", "gameplay/stages/", "ui/story-mode/levels/", "gameplay/dialogue/", "gameplay/notestyles/", "gameplay/playable-characters/", "ui/freeplay/albums/")
        val roots = clean.mapNotNull { path ->
            markers.firstNotNullOfOrNull { marker ->
                val at = if (path.startsWith(marker)) 0 else path.indexOf("/$marker").let { if (it >= 0) it + 1 else -1 }
                if (at >= 0 && path.endsWith(".json")) path.substring(0, at) else null
            }
        }.filterNot { root -> listOf("data/", "_merge/", "_append/", "images/", "assets/").any { root.endsWith(it) } }
        if (roots.isEmpty()) return null
        val meta = clean.filter { it.endsWith("_polymod_meta.json") }.map { it.removeSuffix("_polymod_meta.json") }
        val counted = roots.groupingBy { it }.eachCount()
        return meta.firstOrNull { it in counted } ?: counted.maxByOrNull { it.value }?.key
    }

    fun asStable(files: ModFiles): ModFiles {
        previewRoot(files.paths)?.let { return PreviewAsStableFiles(files, it) }
        val asset = EditorAssetFiles.open(files) ?: return files
        return PreviewAsStableFiles(asset, "")
    }

    internal fun norm(path: String): String = path.replace('\\', '/').trimStart('/')

    internal fun stripLibrary(key: String): String = key.substringAfter(':', key).trim().trimStart('/')

    internal fun ext(path: String): String = path.substringAfterLast('/').substringAfterLast('.', "").lowercase()

    internal fun base(path: String): String = path.substringAfterLast('/').substringBeforeLast('.')

    internal fun isAudio(path: String): Boolean = ext(path) in audioExtensions

    internal fun imageFiles(key: String): List<String> = imageExtensions.map { "images/$key.$it" }

    internal fun parse(text: String): JSONObject? = runCatching { JSONObject(text) }.getOrNull()

    internal fun scriptId(text: String): String? =
        Regex("super\\s*\\(\\s*['\"]([^'\"]+)['\"]").find(text)?.groupValues?.get(1)

    internal fun upgradeMetadata(json: JSONObject): Boolean {
        val version = json.opt("version") as? String ?: return false
        if (!version.startsWith("2.2.") || version == METADATA_VERSION) return false
        json.put("version", METADATA_VERSION)
        return true
    }

    internal fun upgradeCharacter(json: JSONObject) {
        val matrix = json.opt("applyStageMatrix") as? Boolean ?: return
        json.remove("applyStageMatrix")
        val atlas = (json.opt("renderType") as? String).orEmpty().contains("atlas")
        if (!atlas) return
        val settings = json.optJSONObject("atlasSettings") ?: JSONObject()
        if (!settings.has("applyStageMatrix")) settings.put("applyStageMatrix", matrix)
        json.put("atlasSettings", settings)
    }

    internal fun relativeKey(folder: String, value: String): String {
        var base = folder
        var rest = value
        while (rest.startsWith("../")) {
            rest = rest.removePrefix("../")
            base = base.substringBeforeLast('/', "")
        }
        return if (base.isEmpty()) rest else "$base/$rest"
    }

    internal fun rewriteRelative(value: Any?, map: (String) -> String?) {
        when (value) {
            is JSONObject -> value.keys().forEach { key ->
                val inner = value.opt(key)
                if (inner !is String) rewriteRelative(inner, map)
                else if (key == "assetPath" || key.endsWith("Asset")) map(inner)?.let { value.put(key, it) }
            }
            is JSONArray -> for (i in 0 until value.length()) rewriteRelative(value.opt(i), map)
        }
    }

    internal fun rewriteStrings(value: Any?, map: (String) -> String?): Any? = when (value) {
        is JSONObject -> {
            value.keys().forEach { key ->
                val inner = value.opt(key)
                if (inner is String) map(inner)?.let { value.put(key, it) } else rewriteStrings(inner, map)
            }
            value
        }
        is JSONArray -> {
            for (i in 0 until value.length()) {
                val inner = value.opt(i)
                if (inner is String) map(inner)?.let { value.put(i, it) } else rewriteStrings(inner, map)
            }
            value
        }
        else -> value
    }
}

private class EditorAssetFiles(private val base: ModFiles, private val folder: String, private val sources: Map<String, String>) : ModFiles {
    override val paths: List<String> = sources.keys.map { "$folder/$it" }

    private fun source(path: String): String = sources[VSlicePreview.norm(path).removePrefix("$folder/")] ?: path

    override fun open(path: String): InputStream = base.open(source(path))

    override fun size(path: String): Long = base.size(source(path))

    companion object {
        fun open(files: ModFiles): EditorAssetFiles? {
            val clean = files.paths.associateBy { VSlicePreview.norm(it) }
            if (clean.keys.any { path -> listOf("data/", "songs/", "scripts/", "images/", "shared/").any { path.startsWith(it) } }) return null
            val candidates = clean.keys.filter { '/' !in it && it.endsWith(".json") && it != "Animation.json" && !it.startsWith("spritemap") && !it.startsWith("_") }
            if (candidates.isEmpty() || candidates.size > 4) return null
            candidates.forEach { path ->
                val json = VSlicePreview.parse(runCatching { files.open(clean.getValue(path)).use { it.readBytes().decodeToString() } }.getOrDefault("")) ?: return@forEach
                val kind = when {
                    json.optJSONArray("props") != null && json.optJSONObject("characters") != null -> "stages"
                    json.optJSONArray("animations") != null && json.opt("assetPath") is String && json.opt("version") is String -> "characters"
                    else -> return@forEach
                }
                return EditorAssetFiles(files, "gameplay/$kind/${VSlicePreview.base(path)}", clean)
            }
            return null
        }
    }
}

private class PendingFile(val text: String?, val source: (() -> InputStream)?, val files: ModFiles? = null, val from: String? = null)

class PreviewModWriter(private val target: ModWriter) : ModWriter {
    private val files = LinkedHashMap<String, PendingFile>()

    override fun writeText(path: String, text: String) {
        files[VSlicePreview.norm(path)] = PendingFile(text, null)
    }

    override fun copy(path: String, source: () -> InputStream) {
        files[VSlicePreview.norm(path)] = PendingFile(null, source)
    }

    override fun copyFrom(path: String, files: ModFiles, source: String) {
        this.files[VSlicePreview.norm(path)] = PendingFile(null, { files.open(source) }, files, source)
    }

    private class Owner(val kind: String, val id: String, val folder: String)

    fun finish(): List<String> {
        val destinations = LinkedHashMap<String, String>()
        val texts = HashMap<String, String>()
        val readable = setOf("json", "hxc", "hx", "lua")
        files.forEach { (path, file) ->
            val text = file.text ?: if (VSlicePreview.ext(path) in readable) runCatching { file.source?.invoke()?.use { it.readBytes().decodeToString() } }.getOrNull() else null
            if (text != null) texts[path] = text
        }
        val scriptText = texts.filterKeys { VSlicePreview.ext(it) in setOf("hxc", "hx", "lua") }.values.joinToString("\n")
        val assetMoves = LinkedHashMap<String, String>()
        val keyMoves = HashMap<String, String>()
        val kept = LinkedHashSet<String>()
        val counts = LinkedHashMap<String, Int>()
        val usedNames = HashMap<String, MutableSet<String>>()

        fun count(label: String) {
            counts[label] = (counts[label] ?: 0) + 1
        }

        fun dataPath(path: String): Pair<String, Owner?>? {
            val parts = path.split('/')
            fun json(prefix: String) = path.startsWith(prefix) && path.endsWith(".json") && path.count { it == '/' } == prefix.count { it == '/' }
            return when {
                path.startsWith("data/songs/") && parts.size == 4 -> "gameplay/songs/${parts[2]}/${parts[3]}" to null
                path.startsWith("songs/") && parts.size >= 3 -> "gameplay/songs/${parts[1]}/${parts.drop(2).joinToString("/")}" to null
                json("data/characters/") -> {
                    val id = VSlicePreview.base(path)
                    "gameplay/characters/$id/$id.json" to Owner("character", id, "gameplay/characters/$id")
                }
                json("data/stages/") -> {
                    val id = VSlicePreview.base(path)
                    "gameplay/stages/$id/$id.json" to Owner("stage", id, "gameplay/stages/$id")
                }
                json("data/levels/") -> {
                    val id = VSlicePreview.base(path)
                    "ui/story-mode/levels/$id.json" to Owner("level", id, "ui/story-mode/props")
                }
                json("data/players/") -> {
                    val id = VSlicePreview.base(path)
                    "gameplay/playable-characters/$id/$id.json" to null
                }
                json("data/notestyles/") -> {
                    val id = VSlicePreview.base(path)
                    "gameplay/notestyles/$id/$id.json" to null
                }
                parts.size == 4 && parts[0] == "data" && parts[1] == "dialogue" && parts[2] in setOf("boxes", "conversations", "speakers") && path.endsWith(".json") -> {
                    val id = VSlicePreview.base(path)
                    "gameplay/dialogue/${parts[2]}/$id/$id.json" to Owner("dialogue", id, "gameplay/dialogue/${parts[2]}/$id")
                }
                json("data/ui/freeplay/albums/") -> {
                    val id = VSlicePreview.base(path)
                    "ui/freeplay/albums/$id.json" to Owner("album", id, "ui/freeplay/albums")
                }
                json("data/ui/freeplay/styles/") -> {
                    val id = VSlicePreview.base(path)
                    "ui/freeplay/styles/$id/$id.json" to null
                }
                json("data/stickerpacks/") -> "ui/loading/stickers/stickerpacks/${parts.last()}" to null
                else -> null
            }
        }

        fun scriptPath(path: String, text: String): String? {
            if (!path.startsWith("scripts/") || VSlicePreview.ext(path) != "hxc") return null
            val parts = path.split('/')
            val name = parts.last()
            val id = VSlicePreview.scriptId(text)
            return when (parts.getOrNull(1)) {
                "songs" -> id?.let { "gameplay/songs/$it/$name" }
                "characters" -> id?.let { "gameplay/characters/$it/$name" }
                "stages" -> id?.let { "gameplay/stages/$it/$name" }
                "levels" -> "ui/story-mode/levels/$name"
                "notekinds" -> "gameplay/notekinds/$name"
                "players" -> id?.let { "gameplay/playable-characters/$it/$name" }
                "dialogue" -> null
                else -> null
            }
        }

        fun claim(key: String, folder: String, wanted: String): String? {
            val clean = VSlicePreview.stripLibrary(key)
            if (clean.isEmpty() || clean.startsWith("#") || clean.startsWith("gameplay/") || clean.startsWith("ui/")) return null
            keyMoves[clean]?.let { return it }
            val single = VSlicePreview.imageFiles(clean).filter { it in files }
            val folderPrefix = "images/$clean/"
            val nested = files.keys.filter { it.startsWith(folderPrefix) }
            if (single.isEmpty() && nested.isEmpty()) return null
            val names = usedNames.getOrPut(folder) { HashSet() }
            var name = wanted
            var n = 2
            while (!names.add(name)) name = "$wanted-${n++}"
            val newKey = "$folder/$name"
            val keep = scriptText.contains(clean)
            single.forEach { path ->
                assetMoves[path] = "$newKey.${path.substringAfterLast('.')}"
                if (keep) kept += path
            }
            nested.forEach { path ->
                assetMoves[path] = "$newKey/${path.removePrefix(folderPrefix)}"
                if (keep) kept += path
            }
            keyMoves[clean] = newKey
            return newKey
        }

        fun moveIcon(iconId: String) {
            if (iconId.isBlank()) return
            listOf("png", "xml").forEach { e ->
                val health = "images/icons/icon-$iconId.$e"
                if (health in files && health !in assetMoves) {
                    assetMoves[health] = "gameplay/characters/$iconId/icon-$iconId.$e"
                    if (scriptText.contains("icon-$iconId")) kept += health
                }
                val pixel = "images/freeplay/icons/${iconId}pixel.$e"
                if (pixel in files && pixel !in assetMoves) {
                    assetMoves[pixel] = "ui/freeplay/characters/$iconId.$e"
                    if (scriptText.contains("${iconId}pixel")) kept += pixel
                }
            }
        }

        val rewritten = HashMap<String, String>()

        fun rewriteData(path: String, owner: Owner, text: String) {
            val json = VSlicePreview.parse(text) ?: return
            fun field(obj: JSONObject?, key: String, wanted: (String) -> String) {
                if (obj == null) return
                val value = obj.opt(key) as? String ?: return
                claim(value, owner.folder, wanted(VSlicePreview.base(VSlicePreview.stripLibrary(value))))?.let { obj.put(key, it) }
            }
            when (owner.kind) {
                "character" -> {
                    VSlicePreview.upgradeCharacter(json)
                    field(json, "assetPath") { it }
                    json.optJSONArray("animations")?.let { anims ->
                        for (i in 0 until anims.length()) field(anims.optJSONObject(i), "assetPath") { it }
                    }
                    moveIcon(json.optJSONObject("healthIcon")?.optString("id").orEmpty().ifBlank { owner.id })
                }
                "stage" -> json.optJSONArray("props")?.let { props ->
                    for (i in 0 until props.length()) field(props.optJSONObject(i), "assetPath") { it }
                }
                "level" -> {
                    json.opt("titleAsset").let { title ->
                        if (title is String) {
                            val clean = VSlicePreview.stripLibrary(title)
                            val png = "images/$clean.png"
                            if (png in files) {
                                assetMoves[png] = "ui/story-mode/levels/${owner.id}.png"
                                if (scriptText.contains(clean)) kept += png
                                keyMoves[clean] = "ui/story-mode/levels/${owner.id}"
                                json.put("titleAsset", "ui/story-mode/levels/${owner.id}")
                            }
                        }
                    }
                    json.optJSONArray("props")?.let { props ->
                        for (i in 0 until props.length()) field(props.optJSONObject(i), "assetPath") { it }
                    }
                }
                "dialogue" -> field(json, "assetPath") { it }
                "album" -> {
                    field(json, "albumArtAsset") { it }
                    field(json, "albumTitleAsset") { it }
                }
            }
            rewritten[path] = json.toString(2)
        }

        val owners = LinkedHashMap<String, Owner>()
        files.keys.forEach { path ->
            val merge = listOf("_merge/", "_append/").firstOrNull { path.startsWith(it) }
            val inner = merge?.let { path.removePrefix(it) } ?: path
            val mapped = dataPath(inner)
            if (mapped != null) {
                destinations[path] = (merge ?: "") + mapped.first
                if (merge == null) mapped.second?.let { owners[path] = it }
                when {
                    merge != null -> count("Merge patches")
                    inner.startsWith("data/songs/") -> count("Song data")
                    inner.startsWith("songs/") -> count("Song audio")
                    else -> count(inner.removePrefix("data/").substringBefore('/').replaceFirstChar { it.uppercase() })
                }
                return@forEach
            }
            val text = texts[path]
            if (text != null) scriptPath(path, text)?.let {
                destinations[path] = it
                count("Scripts")
            }
        }
        owners.forEach { (path, owner) -> texts[path]?.let { rewriteData(path, owner, it) } }

        texts.keys.filter { it.startsWith("_merge/") || it.startsWith("_append/") }.forEach { path ->
            val text = rewritten[path] ?: texts.getValue(path)
            if (keyMoves.isEmpty()) return@forEach
            val parsed = runCatching { if (text.trimStart().startsWith("[")) JSONArray(text) else JSONObject(text) }.getOrNull() ?: return@forEach
            VSlicePreview.rewriteStrings(parsed, { value -> keyMoves[VSlicePreview.stripLibrary(value)] })
            rewritten[path] = if (parsed is JSONArray) parsed.toString(2) else (parsed as JSONObject).toString(2)
        }

        texts["_polymod_meta.json"]?.let { meta ->
            VSlicePreview.parse(meta)?.let {
                it.put("api_version", VSlicePreview.API_VERSION)
                rewritten["_polymod_meta.json"] = it.toString(2)
            }
        }

        val songMetadata = Regex("data/songs/[^/]+/[^/]+-metadata(?:-[^/]+)?\\.json")
        texts.keys.filter { it.matches(songMetadata) }.forEach { path ->
            VSlicePreview.parse(rewritten[path] ?: texts.getValue(path))?.let { if (VSlicePreview.upgradeMetadata(it)) rewritten[path] = it.toString(2) }
        }

        val scriptChanges = LinkedHashMap<String, Int>()
        val blocked = LinkedHashMap<String, MutableList<String>>()
        texts.keys.filter { VSlicePreview.ext(it) == "hxc" }.forEach { path ->
            val script = VSlicePreviewScripts.toPreview(texts.getValue(path))
            if (script.changes.isNotEmpty()) rewritten[path] = script.text
            script.changes.forEach { scriptChanges[it] = (scriptChanges[it] ?: 0) + 1 }
            script.blocked.forEach { blocked.getOrPut(it) { ArrayList() } += path.substringAfterLast('/') }
        }

        files.forEach { (path, file) ->
            val text = rewritten[path] ?: file.text ?: texts[path]
            val outputs = buildList {
                val moved = destinations[path] ?: assetMoves[path]
                if (moved != null) add(moved)
                if (moved == null || path in kept) add(path)
            }
            outputs.forEach { out ->
                if (text != null) target.writeText(out, text) else if (file.files != null && file.from != null) target.copyFrom(out, file.files, file.from) else file.source?.let { target.copy(out, it) }
            }
        }

        val notes = ArrayList<String>()
        notes += "Made for Preview ${VSlicePreview.PREVIEW} of the Public PlayTest."
        notes += "The mod uses the Public PlayTest layout: songs, charts, audio and song scripts in gameplay/songs/<song>/, characters in gameplay/characters/<id>/ (with icon-<id>.png), stages in gameplay/stages/<id>/, weeks in ui/story-mode/levels/ and freeplay albums in ui/freeplay/albums/."
        notes += "_polymod_meta.json targets api_version ${VSlicePreview.API_VERSION}."
        counts.forEach { (label, value) -> notes += "$label: $value file(s) moved." }
        if (assetMoves.isNotEmpty()) notes += "${assetMoves.size} image file(s) moved next to the data that uses them, and their assetPath values were updated."
        if (kept.isNotEmpty()) notes += "${kept.size} of them are also used by scripts, so a copy stays at the old images/ path."
        scriptChanges.forEach { (change, amount) -> notes += "Scripts: $change ($amount script(s))." }
        blocked.forEach { (api, names) -> notes += "Preview ${VSlicePreview.PREVIEW} blocks $api in scripts; check ${names.distinct().take(6).joinToString()}." }
        notes += "Everything else (images, sounds, music, modules and events) keeps its old path; the PlayTest build still finds it through its compatibility layer."
        return notes
    }
}

private class PreviewAsStableFiles(private val base: ModFiles, private val root: String) : ModFiles {
    private val mapping = LinkedHashMap<String, String>()
    private val keyMoves = HashMap<String, String>()
    private val jsonPaths = HashSet<String>()
    private val scriptPaths = HashSet<String>()
    private val relativeTo = HashMap<String, String>()

    init {
        val sources = base.paths.map { it to VSlicePreview.norm(it) }
        sources.forEach { (original, clean) ->
            if (!clean.startsWith(root)) {
                mapping[clean] = original
                return@forEach
            }
            val rel = clean.removePrefix(root)
            val stable = stablePath(rel) ?: rel
            if (stable.endsWith(".json")) {
                jsonPaths += root + stable
                if (stable != rel) relativeTo[root + stable] = rel.substringBeforeLast('/', "")
            }
            if (stable.endsWith(".hxc") && stable != rel) scriptPaths += root + stable
            mapping[root + stable] = original
        }
    }

    private fun recordKey(from: String, to: String) {
        keyMoves[from.substringBeforeLast('.')] = to.removePrefix("images/").substringBeforeLast('.')
        var fromDir = from.substringBeforeLast('/', "")
        var toDir = to.removePrefix("images/").substringBeforeLast('/', "")
        while (fromDir.isNotEmpty() && toDir.isNotEmpty() && fromDir.substringAfterLast('/') == toDir.substringAfterLast('/')) {
            keyMoves.getOrPut(fromDir) { toDir }
            fromDir = fromDir.substringBeforeLast('/', "")
            toDir = toDir.substringBeforeLast('/', "")
        }
    }

    private fun stablePath(rel: String): String? {
        val merge = listOf("_merge/", "_append/").firstOrNull { rel.startsWith(it) }
        if (merge != null) return stablePath(rel.removePrefix(merge))?.let { merge + it }
        val parts = rel.split('/')
        val name = parts.last()
        val e = VSlicePreview.ext(rel)
        fun owned(folderDepth: Int, kind: String, dataFolder: String, imageFolder: String, scriptFolder: String): String? {
            if (parts.size < folderDepth + 2) return null
            val id = parts[folderDepth]
            val inside = parts.drop(folderDepth + 1).joinToString("/")
            val atlasData = name == "Animation.json" || name.startsWith("spritemap")
            return when {
                inside == "$id.json" -> "$dataFolder/$id.json"
                e == "hxc" && parts.size == folderDepth + 2 -> "$scriptFolder/$name"
                VSlicePreview.isAudio(rel) || (e == "json" && !atlasData) -> null
                kind == "character" && inside.startsWith("icon-") && parts.size == folderDepth + 2 -> ("images/icons/$inside").also { recordKey(rel, it) }
                else -> ("images/$imageFolder/$id/$inside").also { recordKey(rel, it) }
            }
        }
        return when {
            rel.startsWith("gameplay/songs/") && parts.size >= 4 -> {
                val id = parts[2]
                when {
                    parts.size == 4 && e == "json" -> "data/songs/$id/$name"
                    parts.size == 4 && VSlicePreview.isAudio(rel) -> "songs/$id/$name"
                    parts.size == 4 && e == "hxc" -> "scripts/songs/$name"
                    else -> null
                }
            }
            rel.startsWith("gameplay/characters/") -> owned(2, "character", "data/characters", "characters", "scripts/characters")
            rel.startsWith("gameplay/stages/") -> owned(2, "stage", "data/stages", "stages", "scripts/stages")
            rel.startsWith("gameplay/playable-characters/") -> owned(2, "player", "data/players", "players", "scripts/players")
            rel.startsWith("gameplay/notestyles/") -> owned(2, "notestyle", "data/notestyles", "notestyles", "scripts/notestyles")
            rel.startsWith("gameplay/dialogue/") && parts.size >= 5 -> {
                val type = parts[2]
                owned(3, "dialogue", "data/dialogue/$type", "dialogue/$type", "scripts/dialogue/$type")
            }
            rel.startsWith("gameplay/notekinds/") && e == "hxc" -> "scripts/notekinds/$name"
            rel.startsWith("ui/story-mode/levels/") && parts.size == 4 -> when (e) {
                "json" -> "data/levels/$name"
                "hxc" -> "scripts/levels/$name"
                else -> "images/storymenu/titles/$name".also { recordKey(rel, it) }
            }
            rel.startsWith("ui/story-mode/props/") -> "images/storymenu/props/${parts.drop(3).joinToString("/")}".also { recordKey(rel, it) }
            rel.startsWith("ui/freeplay/albums/") && parts.size == 4 && e == "json" && !rel.endsWith("Animation.json") -> "data/ui/freeplay/albums/$name"
            rel.startsWith("ui/freeplay/albums/") -> "images/freeplay/albums/${parts.drop(3).joinToString("/")}".also { recordKey(rel, it) }
            rel.startsWith("ui/freeplay/styles/") && parts.size == 5 && name == "${parts[3]}.json" -> "data/ui/freeplay/styles/$name"
            rel.startsWith("ui/freeplay/characters/") && parts.size == 4 -> "images/freeplay/icons/${VSlicePreview.base(name)}pixel.$e".also { recordKey(rel, it) }
            rel.startsWith("ui/loading/stickers/stickerpacks/") && e == "json" -> "data/stickerpacks/$name"
            else -> null
        }
    }

    override val paths: List<String> = mapping.keys.toList()

    override fun open(path: String): InputStream {
        val clean = VSlicePreview.norm(path)
        val original = mapping[clean] ?: return base.open(path)
        if (clean in scriptPaths) {
            val script = base.open(original).use { it.readBytes().decodeToString() }
            return ByteArrayInputStream(VSlicePreviewScripts.toStable(script).encodeToByteArray())
        }
        if (clean !in jsonPaths || keyMoves.isEmpty()) return base.open(original)
        val text = base.open(original).use { it.readBytes().decodeToString() }
        val parsed = runCatching { if (text.trimStart().startsWith("[")) JSONArray(text) else JSONObject(text) }.getOrNull()
            ?: return ByteArrayInputStream(text.encodeToByteArray())
        var changed = false
        VSlicePreview.rewriteStrings(parsed) { value ->
            keyMoves[VSlicePreview.stripLibrary(value)]?.also { changed = true }
        }
        relativeTo[clean]?.let { folder ->
            VSlicePreview.rewriteRelative(parsed) { value ->
                keyMoves[VSlicePreview.relativeKey(folder, value)]?.also { changed = true }
            }
        }
        val out = if (!changed) text else if (parsed is JSONArray) parsed.toString(2) else (parsed as JSONObject).toString(2)
        return ByteArrayInputStream(out.encodeToByteArray())
    }

    override fun size(path: String): Long = mapping[VSlicePreview.norm(path)]?.let { base.size(it) } ?: base.size(path)
}
