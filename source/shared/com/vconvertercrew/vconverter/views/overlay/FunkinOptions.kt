package com.vconvertercrew.vconverter.views.overlay

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.ColorMatrix
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.vconvertercrew.vconverter.core.OptionsCamera
import com.vconvertercrew.vconverter.core.OptionsLayout
import com.vconvertercrew.vtouch.vMenuNavigation
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

object MenuInput {
    var touch: Boolean = true
}

private class OptionsPage(val source: MenuOption.Submenu?) {
    var selected by mutableIntStateOf(0)
    var preferences: Boolean? = null
    var camera: OptionsCamera = OptionsCamera(false)
}

private class CheckState(var value: Boolean, var since: Float)

private class Flicker(val option: String, val index: Int, val since: Float)

private val optionsFilter = ColorFilter.colorMatrix(ColorMatrix(OptionsLayout.background))

@Composable
fun FunkinOptionsMenu(
    title: String,
    options: List<MenuOption>,
    art: MenuArt,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
    closeRequests: Int = 0,
    plain: Boolean = false,
    overlay: @Composable BoxScope.() -> Unit = {}
) {
    val pages = remember { mutableStateListOf(OptionsPage(null)) }
    val exitOption = remember { MenuOption.Action("Exit", "") {} }
    val page = pages.last()
    val root = page.source == null
    val exitRow = plain && root && !MenuInput.touch
    val shown = page.source?.options?.invoke() ?: if (exitRow) options + exitOption else options
    val preferences = shown.any { it.isPreference }
    if (page.preferences != preferences) {
        page.preferences = preferences
        page.camera = OptionsCamera(preferences)
    }
    val live = rememberUpdatedState(shown)
    val closeAction = rememberUpdatedState(onClose)
    var editing by remember { mutableStateOf<MenuOption.TextEntry?>(null) }
    var draft by remember { mutableStateOf("") }
    var asking by remember { mutableStateOf<MenuOption.Confirm?>(null) }
    var agree by remember { mutableStateOf(true) }
    var flicker by remember { mutableStateOf<Flicker?>(null) }
    var closing by remember { mutableStateOf(false) }
    var backFrame by remember { mutableIntStateOf(0) }
    var time by remember { mutableFloatStateOf(0f) }
    var area by remember { mutableStateOf(IntSize(1280, 720)) }
    val scope = rememberCoroutineScope()
    val focus = remember { FocusRequester() }
    val fade by animateFloatAsState(if (closing) 0f else 1f, tween(180), label = "fade")
    val checks = remember { HashMap<String, CheckState>() }
    val rects = remember { arrayOf<List<Rect>>(emptyList()) }
    val backRect = remember { arrayOf(Rect.Zero) }
    val promptRects = remember { arrayOf(Rect.Zero, Rect.Zero) }
    val showBack = !exitRow && art.back != null
    val scale = OptionsLayout.scale(area.width.toFloat(), area.height.toFloat())

    fun current(): MenuOption? = live.value.getOrNull(pages.last().selected)

    fun close() {
        if (closing) return
        closing = true
        UiSound.click()
        scope.launch {
            if (showBack) art.back?.takeIf { it.skin.playOnPress }?.let { back ->
                for (i in back.frames.indices) {
                    backFrame = i
                    delay(back.skin.frameMillis)
                }
            }
            FunkinTransition.go { closeAction.value() }
        }
    }

    fun back() {
        if (closing || flicker != null) return
        if (asking != null) {
            asking = null
            UiSound.click()
            return
        }
        if (pages.size == 1) {
            close()
            return
        }
        pages.removeAt(pages.lastIndex)
        UiSound.click()
    }

    fun move(change: Int) {
        if (closing || flicker != null || asking != null) return
        val size = live.value.size
        if (size == 0 || change == 0) return
        pages.last().selected = OptionsLayout.wrap(pages.last().selected, change, size)
        UiSound.click()
    }

    fun adjust(direction: Int) {
        if (closing || flicker != null) return
        if (asking != null) {
            agree = direction > 0
            UiSound.click()
            return
        }
        val option = current() as? MenuOption.Stepper ?: return
        option.step(direction)
        UiSound.click()
    }

    fun fire(option: MenuOption) {
        when (option) {
            is MenuOption.Toggle -> option.toggle()
            is MenuOption.Stepper -> option.step(1)
            is MenuOption.TextEntry -> {
                draft = option.current()
                editing = option
            }
            is MenuOption.Action -> if (option === exitOption) close() else option.run()
            is MenuOption.Submenu -> pages.add(OptionsPage(option))
            is MenuOption.Confirm -> {
                agree = true
                asking = option
            }
        }
    }

    fun flickerThen(name: String, index: Int, run: () -> Unit) {
        flicker = Flicker(name, index, time)
        scope.launch {
            delay((OptionsLayout.FLICKER_SECONDS * 1000).toLong())
            flicker = null
            run()
        }
    }

    fun accept() {
        if (closing || flicker != null) return
        asking?.let { question ->
            UiSound.click()
            val yes = agree
            flickerThen(if (yes) YES else NO, -1) {
                asking = null
                if (yes) question.run()
            }
            return
        }
        val option = current() ?: return
        UiSound.click()
        if (option is MenuOption.Stepper || option is MenuOption.TextEntry || (option is MenuOption.Action && option.instant)) fire(option)
        else flickerThen(option.label, pages.last().selected) { fire(option) }
    }

    LaunchedEffect(closeRequests) {
        if (closeRequests > 0) {
            if (editing != null) editing = null else back()
        }
    }

    LaunchedEffect(shown.size, pages.size) {
        if (page.selected >= shown.size) page.selected = max(0, shown.size - 1)
    }

    LaunchedEffect(editing) {
        if (editing == null) runCatching { focus.requestFocus() }
    }

    LaunchedEffect(Unit) {
        var last = 0L
        while (true) withFrameNanos { now ->
            val elapsed = if (last == 0L) 0f else ((now - last) / 1_000_000_000f).coerceIn(0f, 0.1f)
            last = now
            val top = pages.last()
            top.camera.follow(top.selected, area.height / OptionsLayout.scale(area.width.toFloat(), area.height.toFloat()))
            top.camera.update(elapsed)
            time += elapsed
        }
    }

    Box(
        modifier
            .fillMaxSize()
            .background(Color.Black)
            .focusRequester(focus)
            .focusable()
            .onKeyEvent { event ->
                if (event.type != KeyEventType.KeyDown || editing != null) return@onKeyEvent false
                when (event.key) {
                    Key.DirectionUp, Key.W -> move(-1)
                    Key.DirectionDown, Key.S -> move(1)
                    Key.DirectionLeft, Key.A -> adjust(-1)
                    Key.DirectionRight, Key.D -> adjust(1)
                    Key.Enter, Key.NumPadEnter, Key.Spacebar, Key.Z -> accept()
                    Key.Escape, Key.Backspace, Key.Back, Key.X -> back()
                    else -> return@onKeyEvent false
                }
                true
            }
            .onSizeChanged { if (it.width > 0 && it.height > 0) area = it }
            .pointerInput(Unit) {
                awaitPointerEventScope {
                    var start = Offset.Zero
                    var used = 0
                    while (true) {
                        val change = awaitPointerEvent(PointerEventPass.Initial).changes.firstOrNull() ?: continue
                        if (change.pressed && !change.previousPressed) {
                            start = change.position
                            used = 0
                        } else if (change.pressed && editing == null && asking == null && current() is MenuOption.Stepper) {
                            val moved = change.position - start
                            val unit = 90f * OptionsLayout.scale(size.width.toFloat(), size.height.toFloat())
                            val steps = if (abs(moved.x) > abs(moved.y)) (moved.x / unit).toInt() else used
                            while (used != steps) {
                                val direction = if (steps > used) 1 else -1
                                adjust(direction)
                                used += direction
                            }
                        }
                    }
                }
            }
            .vMenuNavigation(
                key = shown.size to pages.size,
                step = { (if (pages.last().preferences == true) OptionsLayout.PREFERENCE_STEP else OptionsLayout.ITEM_STEP) * OptionsLayout.scale(area.width.toFloat(), area.height.toFloat()) },
                onMove = { move(it) },
                onTap = { tap ->
                    if (flicker == null && !closing) {
                        if (asking != null) {
                            val hit = promptRects.indexOfFirst { it.contains(tap) }
                            if (hit >= 0) {
                                agree = hit == 0
                                accept()
                            }
                        } else if (backRect[0].contains(tap)) {
                            back()
                        } else {
                            val hit = rects[0].indexOfFirst { it.contains(tap) }
                            if (hit >= 0) {
                                val same = pages.last().selected == hit
                                pages.last().selected = hit
                                if (!same && current() is MenuOption.Stepper) UiSound.click() else accept()
                            }
                        }
                    }
                },
                onBack = { if (current() !is MenuOption.Stepper || asking != null) back() },
                enabled = { editing == null }
            )
    ) {
        Canvas(Modifier.fillMaxSize()) {
            val now = time
            val w = size.width
            val h = size.height
            val s = OptionsLayout.scale(w, h)
            val viewWidth = w / s
            val viewHeight = h / s
            val tick = (now * 24f).toInt()
            (art.options ?: art.background)?.let { bg ->
                val cover = max(w / bg.width, h / bg.height) * 1.1f
                val dw = bg.width * cover
                val dh = bg.height * cover
                drawImage(
                    bg,
                    dstOffset = IntOffset(((w - dw) / 2).roundToInt(), ((h - dh) / 2).roundToInt()),
                    dstSize = IntSize(dw.roundToInt(), dh.roundToInt()),
                    alpha = fade,
                    colorFilter = if (art.options != null) optionsFilter else null
                )
            }
            val font = art.font
            val scroll = page.camera.scroll
            val centered = if (preferences) 0f else max(0f, (viewHeight - OptionsLayout.HEIGHT) / 2f)
            val hits = ArrayList<Rect>(shown.size)
            val lineHeight = font?.lineHeight ?: 70f
            shown.forEachIndexed { index, option ->
                val selected = index == page.selected
                val y = (if (preferences) OptionsLayout.preferenceY(index) else OptionsLayout.itemY(index)) - scroll + centered
                val row = if (preferences) OptionsLayout.PREFERENCE_STEP else OptionsLayout.ITEM_STEP
                val rowTop = y + lineHeight / 2f - row / 2f
                val label = option.label.uppercase()
                val labelWidth = font?.width(label) ?: (label.length * 45f)
                val value = (option as? MenuOption.Stepper)?.value()
                val valueWidth = value?.let { font?.width(it, bold = false) ?: (it.length * 40f) }
                val x = if (preferences) OptionsLayout.labelX(selected, valueWidth) else max(10f, (viewWidth - labelWidth) / 2f)
                val fit = OptionsLayout.fit(x, labelWidth, viewWidth)
                hits += if (preferences) Rect(0f, rowTop * s, w, (rowTop + row) * s)
                else Rect((x - 40f) * s, rowTop * s, (x + labelWidth * fit + 40f) * s, (rowTop + row) * s)
                if (rowTop + row * 1.6f < 0 || rowTop - row > viewHeight) return@forEachIndexed
                if (option is MenuOption.Toggle) {
                    val on = option.checked()
                    val state = checks.getOrPut("${pages.size}/${option.label}") { CheckState(on, now) }
                    if (state.value != on) {
                        state.value = on
                        state.since = now
                    }
                    drawCheckbox(art.checkbox, on, now - state.since, 0f, (y - OptionsLayout.PREFERENCE_TOP) * s, s, fade)
                }
                if (font == null) return@forEachIndexed
                if (value != null) with(font) { draw(value, OptionsLayout.VALUE_X * s, y * s, s, fade, tick, bold = false) }
                val blink = flicker?.takeIf { it.index == index && it.option == option.label }
                if (blink == null || OptionsLayout.flickerVisible(now - blink.since)) {
                    val shift = lineHeight * (1f - fit) / 2f
                    with(font) { draw(label, x * s, (y + shift) * s, s * fit, (if (selected) 1f else 0.6f) * fade, tick) }
                }
            }
            rects[0] = hits
            backRect[0] = if (showBack) art.back?.let { back -> with(back) { draw(backFrame, s, fade) } } ?: Rect.Zero else Rect.Zero
        }
        if (art.font == null) {
            Column(Modifier.align(Alignment.CenterStart).padding(start = 32.dp)) {
                shown.forEachIndexed { index, option ->
                    val text = option.value()?.let { "${option.label}: $it" } ?: option.label
                    Text(text.uppercase(), color = Color.White.copy(alpha = if (index == page.selected) 1f else 0.6f), fontSize = 28.sp, fontWeight = FontWeight.Black)
                }
            }
        }
        if (!plain) Text(
            (page.source?.let { "$title / ${it.title}" } ?: title).uppercase(),
            color = Color.White,
            fontSize = 14.sp,
            fontWeight = FontWeight.Bold,
            modifier = Modifier.align(Alignment.TopStart).padding(16.dp).clip(RoundedCornerShape(8.dp)).background(Color(0x66000000)).padding(horizontal = 10.dp, vertical = 4.dp)
        )
        overlay()
        val described = shown.getOrNull(page.selected)?.takeIf { it.hint.isNotBlank() && (!plain || !root) }
        if (described != null) {
            val extra = if (described is MenuOption.TextEntry) described.current().ifBlank { described.placeholder.ifBlank { "(empty)" } }.let { "\n$it" } else ""
            Description(described.hint + extra, scale, area, if (showBack) art.back?.bounds(area.width.toFloat(), area.height.toFloat(), scale) else null)
        }
        asking?.let { question ->
            Canvas(Modifier.fillMaxSize()) {
                val s = OptionsLayout.scale(size.width, size.height)
                drawPrompt(question, art.font, s, agree, flicker, time, promptRects)
            }
            if (art.font == null) Text(question.question.joinToString("\n"), color = Color.Black, fontSize = 24.sp, modifier = Modifier.align(Alignment.Center))
        }
        editing?.let { option ->
            Box(Modifier.fillMaxSize().background(Color(0x99000000)), contentAlignment = Alignment.Center) {
                Column(
                    Modifier.padding(24.dp).widthIn(max = 520.dp).fillMaxWidth().clip(RoundedCornerShape(16.dp)).background(Color(0xFF1B1B26)).padding(18.dp)
                ) {
                    Text(option.label.uppercase(), color = Color.White, fontWeight = FontWeight.Bold, fontSize = 16.sp)
                    OutlinedTextField(
                        value = draft,
                        onValueChange = { draft = it },
                        singleLine = true,
                        placeholder = { Text(option.placeholder) },
                        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Done),
                        keyboardActions = KeyboardActions(onDone = {
                            option.set(draft)
                            editing = null
                        }),
                        colors = OutlinedTextFieldDefaults.colors(focusedTextColor = Color.White, unfocusedTextColor = Color.White, focusedBorderColor = Color(0xFFEA71FD)),
                        modifier = Modifier.fillMaxWidth().padding(top = 10.dp).onKeyEvent { event ->
                            if (event.type == KeyEventType.KeyDown && event.key == Key.Escape) {
                                editing = null
                                true
                            } else false
                        }
                    )
                    Row(Modifier.fillMaxWidth().padding(top = 10.dp), horizontalArrangement = Arrangement.End) {
                        TextButton(onClick = UiSound.wrap { editing = null }) { Text("CANCEL", color = Color(0xFFB8B8C8)) }
                        TextButton(onClick = UiSound.wrap {
                            option.set(draft)
                            editing = null
                        }) { Text("SAVE", color = Color(0xFFEA71FD), fontWeight = FontWeight.Bold) }
                    }
                }
            }
        }
    }
}

private const val YES = "yes"
private const val NO = "no"

@Composable
private fun BoxScope.Description(text: String, scale: Float, area: IntSize, back: Rect?) {
    val density = LocalDensity.current
    val full = OptionsLayout.DESCRIPTION_WIDTH * scale
    val free = if (back == null || back.left < area.width / 2f) full else (2f * (back.left - area.width / 2f) - 16f * scale).coerceAtLeast(area.width * 0.55f)
    val width = with(density) { min(min(full, free), area.width * 0.94f).toDp() }
    val fontSize = with(density) { (OptionsLayout.DESCRIPTION_TEXT * scale).toSp() }
    val lift = with(density) { (24f * scale).toDp() }
    Text(
        text,
        color = Color.White,
        fontSize = if (fontSize.value < 12f) 12.sp else if (fontSize.value > 26f) 26.sp else fontSize,
        fontFamily = FontFamily.Monospace,
        fontWeight = FontWeight.Bold,
        textAlign = TextAlign.Center,
        modifier = Modifier
            .align(Alignment.BottomCenter)
            .padding(bottom = lift)
            .widthIn(min = width, max = width)
            .background(Color(0x99000000))
            .padding(horizontal = 10.dp, vertical = 8.dp)
    )
}

private fun DrawScope.drawCheckbox(sheet: SpriteSheet?, on: Boolean, elapsed: Float, left: Float, top: Float, scale: Float, alpha: Float) {
    if (sheet != null) {
        val frames = sheet.prefixed(if (on) "Check Box selecting animation" else "Check Box unselected")
        val frame = frames.getOrNull(min(frames.lastIndex, max(0, (elapsed * 24f).toInt())))
        if (frame != null) {
            val x = left + (if (on) 4f else 21f) * scale
            val y = top + (if (on) -36.25f else 33.75f) * scale
            with(sheet) { drawFrame(frame, x, y, scale * 0.7f, alpha) }
            return
        }
    }
    val progress = (elapsed / 0.4f).coerceIn(0f, 1f)
    val pop = if (on) 1f + 0.16f * sin(progress * PI.toFloat()) else 1f
    val center = Offset(left + 57f * scale, top + 70f * scale)
    val half = 33f * scale * pop
    val corner = CornerRadius(14f * scale * pop)
    val box = Offset(center.x - half, center.y - half)
    val side = Size(half * 2f, half * 2f)
    drawRoundRect(if (on) Color(0xFF6D4BD8) else Color(0xFFF4F1FF), box, side, corner, alpha = alpha)
    drawRoundRect(Color(0xFF14101F), box, side, corner, alpha = alpha, style = Stroke(8f * scale * pop))
    if (!on) return
    val points = listOf(Offset(-20f, -2f), Offset(-4f, 16f), Offset(34f, -38f)).map { Offset(center.x + it.x * scale * pop, center.y + it.y * scale * pop) }
    val first = (progress / 0.35f).coerceIn(0f, 1f)
    val second = ((progress - 0.35f) / 0.4f).coerceIn(0f, 1f)
    val path = Path().apply {
        moveTo(points[0].x, points[0].y)
        lineTo(points[0].x + (points[1].x - points[0].x) * first, points[0].y + (points[1].y - points[0].y) * first)
        if (second > 0f) lineTo(points[1].x + (points[2].x - points[1].x) * second, points[1].y + (points[2].y - points[1].y) * second)
    }
    drawPath(path, Color(0xFF14101F), alpha = alpha, style = Stroke(24f * scale * pop, cap = StrokeCap.Round, join = StrokeJoin.Round))
    drawPath(path, Color(0xFF8CFFB4), alpha = alpha, style = Stroke(12f * scale * pop, cap = StrokeCap.Round, join = StrokeJoin.Round))
}

private fun DrawScope.drawPrompt(prompt: MenuOption.Confirm, font: AlphabetFont?, scale: Float, agree: Boolean, flicker: Flicker?, now: Float, hits: Array<Rect>) {
    val margin = OptionsLayout.PROMPT_MARGIN
    val viewWidth = size.width / scale
    val viewHeight = size.height / scale
    val boxWidth = viewWidth - margin * 2f
    val boxHeight = min(viewHeight - margin * 2f, OptionsLayout.HEIGHT - margin * 2f)
    val top = (viewHeight - boxHeight) / 2f
    drawRect(Color(0x80000000))
    drawRect(Color(0xFFFAFD6D), Offset(margin * scale, top * scale), Size(boxWidth * scale, boxHeight * scale))
    val tick = (now * 24f).toInt()
    val lines = prompt.question.map { it.uppercase() }
    val buttons = listOf(prompt.accept.uppercase(), "CANCEL")
    val widths = buttons.map { font?.width(it) ?: (it.length * 45f) }
    val lineHeight = font?.lineHeight ?: 70f
    val textWidth = lines.maxOfOrNull { font?.width(it) ?: (it.length * 45f) } ?: 0f
    val fit = min(1f, (boxWidth - 40f) / max(1f, textWidth))
    val left = (viewWidth - textWidth * fit) / 2f
    if (font != null) lines.forEachIndexed { index, line ->
        with(font) { draw(line, left * scale, (top + 20f + index * lineHeight * 1.35f * fit) * scale, scale * fit, 1f, tick) }
    }
    val buttonFit = min(1f, (boxWidth - 60f) / max(1f, widths.sum()))
    val y = top + boxHeight - lineHeight * buttonFit - 12f
    val xs = listOf(margin + boxWidth - widths[0] * buttonFit - 10f, margin + 10f)
    buttons.forEachIndexed { index, text ->
        val chosen = (index == 0) == agree
        hits[index] = Rect((xs[index] - 20f) * scale, (y - 20f) * scale, (xs[index] + widths[index] * buttonFit + 20f) * scale, (y + lineHeight + 20f) * scale)
        val blink = flicker?.takeIf { it.index < 0 && chosen }
        if (font != null && (blink == null || OptionsLayout.flickerVisible(now - blink.since))) {
            with(font) { draw(text, xs[index] * scale, y * scale, scale * buttonFit, if (chosen) 1f else 0.6f, tick) }
        }
    }
}
