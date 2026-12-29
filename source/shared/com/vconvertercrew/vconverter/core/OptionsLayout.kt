package com.vconvertercrew.vconverter.core

import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow

object OptionsLayout {
    const val WIDTH = 1280f
    const val HEIGHT = 720f
    const val ITEM_STEP = 100f
    const val ITEM_TOP = 100f
    const val PREFERENCE_STEP = 120f
    const val PREFERENCE_TOP = 30f
    const val INDENT = 120f
    const val SELECTED_INDENT = 150f
    const val VALUE_X = 15f
    const val VALUE_OVERLAP = 75f
    const val PROMPT_MARGIN = 100f
    const val FLICKER_SECONDS = 1f
    const val FLICKER_INTERVAL = 0.06f
    const val DESCRIPTION_CENTER = 90f
    const val DESCRIPTION_WIDTH = 1200f
    const val DESCRIPTION_TEXT = 32f

    val background = floatArrayOf(
        0.72f, 0f, 0f, 0f, 0f,
        0.072f, 0f, 0.648f, 0f, 0f,
        0.072f, 0.3888f, 0.2592f, 0f, 0f,
        0f, 0f, 0f, 1f, 0f
    )

    fun scale(width: Float, height: Float): Float = min(width / WIDTH, height / HEIGHT).coerceAtLeast(0.2f)

    fun itemY(index: Int): Float = ITEM_TOP + index * ITEM_STEP

    fun preferenceY(index: Int): Float = PREFERENCE_TOP + index * PREFERENCE_STEP

    fun labelX(selected: Boolean, valueWidth: Float? = null): Float =
        (if (selected) SELECTED_INDENT else INDENT) + (valueWidth?.let { it - VALUE_OVERLAP } ?: 0f)

    fun fit(x: Float, width: Float, viewWidth: Float): Float {
        val room = viewWidth - x - 20f
        return if (width <= room || width <= 0f) 1f else (room / width).coerceIn(0.3f, 1f)
    }

    fun flickerVisible(elapsed: Float): Boolean = (elapsed / FLICKER_INTERVAL).toInt() % 2 == 0

    fun wrap(index: Int, change: Int, size: Int): Int = if (size <= 0) 0 else ((index + change) % size + size) % size
}

class OptionsCamera(private val preferences: Boolean) {
    private val deadTop = if (preferences) 160f else 75f
    private val deadMargin = if (preferences) 320f else 110f
    private val minScroll = if (preferences) 0f else -75f
    private var target = minScroll
    private var placed = false

    var scroll = minScroll
        private set

    fun follow(index: Int, viewHeight: Float) {
        val y = if (preferences) OptionsLayout.preferenceY(index) else OptionsLayout.itemY(index)
        val deadHeight = viewHeight - deadMargin
        val top = y - deadTop
        if (target > top) target = top
        val bottom = y + TARGET_HEIGHT - deadTop - deadHeight
        if (target < bottom) target = bottom
        if (!placed) {
            placed = true
            scroll = max(minScroll, target)
        }
    }

    fun update(elapsed: Float) {
        scroll = max(minScroll, scroll + (target - scroll) * (1f - (1f - LERP).pow(elapsed * 60f)))
    }

    private companion object {
        const val TARGET_HEIGHT = 70f
        const val LERP = 0.085f
    }
}
