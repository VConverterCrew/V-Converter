package com.vconvertercrew.vconverter.views.overlay

import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import com.vconvertercrew.vconverter.tools.editor.AtlasFrame
import com.vconvertercrew.vconverter.tools.editor.SpriteAtlas
import com.vconvertercrew.vconverter.views.skin.SkinJson
import kotlin.math.max
import kotlin.math.roundToInt

class SpriteSheet(val image: ImageBitmap, val atlas: SpriteAtlas) {
    private val groups: Map<String, List<AtlasFrame>> = atlas.frames
        .groupBy { frame -> if (frame.name.length > 4 && frame.name.takeLast(4).all { it.isDigit() }) frame.name.dropLast(4) else frame.name }
        .mapValues { (_, frames) -> frames.sortedBy { it.name } }

    private val prefixes = HashMap<String, List<AtlasFrame>>()

    fun animation(prefix: String): List<AtlasFrame> = groups[prefix].orEmpty()

    fun prefixed(prefix: String): List<AtlasFrame> = groups[prefix] ?: prefixes.getOrPut(prefix) {
        atlas.frames.filter { it.name.startsWith(prefix) }.sortedBy { it.name }
    }

    fun DrawScope.drawFrame(frame: AtlasFrame, left: Float, top: Float, scale: Float, alpha: Float = 1f, colorFilter: ColorFilter? = null) {
        drawImage(
            image = image,
            srcOffset = IntOffset(frame.x, frame.y),
            srcSize = IntSize(frame.width, frame.height),
            dstOffset = IntOffset((left - frame.frameX * scale).roundToInt(), (top - frame.frameY * scale).roundToInt()),
            dstSize = IntSize(max(1, (frame.width * scale).roundToInt()), max(1, (frame.height * scale).roundToInt())),
            alpha = alpha,
            colorFilter = colorFilter
        )
    }

    companion object {
        fun create(image: ImageBitmap?, xml: String?): SpriteSheet? {
            if (image == null || xml == null) return null
            val atlas = runCatching { SpriteAtlas.parse(xml) }.getOrNull() ?: return null
            return SpriteSheet(image, atlas).takeIf { atlas.frames.isNotEmpty() }
        }
    }
}

class AlphabetFont(val sheet: SpriteSheet) {
    val lineHeight: Float = listOf("A bold", "B bold", "O bold").flatMap { sheet.animation(it) }.maxOfOrNull { it.frameHeight }?.toFloat() ?: 70f

    fun glyph(char: Char, bold: Boolean): List<AtlasFrame> {
        val prefix = when {
            char.isLetter() && char.code < 128 -> when {
                bold -> "${char.uppercaseChar()} bold"
                char.isUpperCase() -> "$char capital"
                else -> "$char lowercase"
            }
            char.isDigit() -> char.toString()
            else -> symbols[char] ?: char.toString()
        }
        return sheet.animation(prefix).ifEmpty { if (char.isLetter()) sheet.animation("${char.uppercaseChar()} bold") else emptyList() }
    }

    fun width(text: String, bold: Boolean = true): Float = text.fold(0f) { total, char -> total + advance(char, bold) }

    private fun advance(char: Char, bold: Boolean): Float =
        if (char == ' ') SPACE else glyph(char, bold).firstOrNull()?.let { it.frameWidth + GAP } ?: SPACE

    fun DrawScope.draw(text: String, left: Float, top: Float, scale: Float, alpha: Float, tick: Int, bold: Boolean = true) {
        var x = left
        text.forEach { char ->
            val frames = if (char == ' ') emptyList() else glyph(char, bold)
            val frame = frames.getOrNull(tick % max(1, frames.size))
            if (frame != null) {
                val y = top + (lineHeight - frame.frameHeight) * scale * (if (char == '-') 0.5f else 1f)
                with(sheet) { drawFrame(frame, x, y, scale, alpha) }
            }
            x += advance(char, bold) * scale
        }
    }

    companion object {
        const val SPACE = 40f
        const val GAP = 2f
        const val IMAGE = "ui/menu/alphabet.png"
        const val ATLAS = "ui/menu/alphabet.xml"
        const val BACKGROUND = "ui/menu/menuBGMagenta.png"
        const val OPTIONS_BACKGROUND = "ui/menu/menuBG.png"
        const val CHECKBOX_IMAGE = "ui/menu/checkbox.png"
        const val CHECKBOX_ATLAS = "ui/menu/checkbox.xml"
        const val BACK_IMAGE = "ui/mobile/backButton.png"
        const val BACK_ATLAS = "ui/mobile/backButton.xml"

        private val symbols = mapOf(
            '#' to "hashtag ", '$' to "dollarsign ", '&' to "amp", '\'' to "apostraphie", ',' to "comma",
            '!' to "exclamation point", '/' to "forward slash", '.' to "period", '?' to "question mark"
        )

        fun create(image: ImageBitmap?, xml: String?): AlphabetFont? = SpriteSheet.create(image, xml)?.let { AlphabetFont(it) }
    }
}

sealed class MenuOption(val label: String, val hint: String) {
    abstract fun value(): String?

    class Toggle(label: String, hint: String, val checked: () -> Boolean, val set: (Boolean) -> Unit) : MenuOption(label, hint) {
        override fun value(): String = if (checked()) "ON" else "OFF"
        fun toggle() = set(!checked())
    }

    class Stepper(label: String, hint: String, private val display: () -> String, val step: (Int) -> Unit) : MenuOption(label, hint) {
        override fun value(): String = display()
    }

    class TextEntry(label: String, hint: String, val current: () -> String, val set: (String) -> Unit, val placeholder: String = "") : MenuOption(label, hint) {
        override fun value(): String? = null
    }

    class Action(label: String, hint: String, val instant: Boolean = false, val run: () -> Unit) : MenuOption(label, hint) {
        override fun value(): String? = null
    }

    class Submenu(label: String, hint: String, val title: String = label, val options: () -> List<MenuOption>) : MenuOption(label, hint) {
        override fun value(): String? = null
    }

    class Confirm(label: String, hint: String, val question: List<String>, val accept: String, val run: () -> Unit) : MenuOption(label, hint) {
        override fun value(): String? = null
    }

    val isPreference: Boolean get() = this is Toggle || this is Stepper || this is TextEntry
}

class MenuArt(val font: AlphabetFont?, val background: ImageBitmap?, val back: BackButtonArt?, val options: ImageBitmap? = null, val checkbox: SpriteSheet? = null) {
    companion object {
        var last: MenuArt? = null
            private set

        fun load(image: (String) -> ImageBitmap?, text: (String) -> String?): MenuArt = MenuArt(
            AlphabetFont.create(image(AlphabetFont.IMAGE), text(AlphabetFont.ATLAS)),
            image(AlphabetFont.BACKGROUND),
            BackButtonArt.load(SkinJson.backButton(text(SkinJson.BACK_BUTTON)), image, text),
            image(AlphabetFont.OPTIONS_BACKGROUND),
            SpriteSheet.create(runCatching { image(AlphabetFont.CHECKBOX_IMAGE) }.getOrNull(), runCatching { text(AlphabetFont.CHECKBOX_ATLAS) }.getOrNull())
        ).also { last = it }
    }
}
