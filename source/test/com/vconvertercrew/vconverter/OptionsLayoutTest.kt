package com.vconvertercrew.vconverter

import com.vconvertercrew.vconverter.core.OptionsCamera
import com.vconvertercrew.vconverter.core.OptionsLayout
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class OptionsLayoutTest {
    @Test
    fun rowsSitWhereFunkinPutsThem() {
        assertEquals(100f, OptionsLayout.itemY(0), 0.01f)
        assertEquals(500f, OptionsLayout.itemY(4), 0.01f)
        assertEquals(30f, OptionsLayout.preferenceY(0), 0.01f)
        assertEquals(390f, OptionsLayout.preferenceY(3), 0.01f)
        assertEquals(120f, OptionsLayout.labelX(false), 0.01f)
        assertEquals(150f, OptionsLayout.labelX(true), 0.01f)
        assertEquals(275f, OptionsLayout.labelX(true, 200f), 0.01f)
        assertEquals(1f, OptionsLayout.scale(1280f, 720f), 0.001f)
    }

    @Test
    fun cameraFollowsTheSelectedRowWithAMargin() {
        val camera = OptionsCamera(true)
        camera.follow(0, 720f)
        assertEquals(0f, camera.scroll, 0.01f)
        camera.follow(9, 720f)
        repeat(600) { camera.update(1f / 60f) }
        assertEquals(OptionsLayout.preferenceY(9) + 70f - 560f, camera.scroll, 0.5f)
        camera.follow(0, 720f)
        repeat(600) { camera.update(1f / 60f) }
        assertEquals(0f, camera.scroll, 0.5f)
        val list = OptionsCamera(false)
        list.follow(0, 720f)
        assertEquals(-75f, list.scroll, 0.01f)
        list.follow(5, 720f)
        repeat(600) { list.update(1f / 60f) }
        assertEquals(-15f, list.scroll, 0.5f)
    }

    @Test
    fun reopenedPagesStartOnTheSelectedRow() {
        val camera = OptionsCamera(true)
        camera.follow(9, 720f)
        assertEquals(OptionsLayout.preferenceY(9) - 490f, camera.scroll, 0.5f)
    }

    @Test
    fun flickerFitAndWrap() {
        assertTrue(OptionsLayout.flickerVisible(0f))
        assertFalse(OptionsLayout.flickerVisible(0.07f))
        assertTrue(OptionsLayout.flickerVisible(0.13f))
        assertEquals(1f, OptionsLayout.fit(150f, 700f, 1280f), 0.001f)
        assertEquals(0.5f, OptionsLayout.fit(150f, 2220f, 1280f), 0.001f)
        assertEquals(4, OptionsLayout.wrap(0, -1, 5))
        assertEquals(0, OptionsLayout.wrap(4, 1, 5))
        assertEquals(0, OptionsLayout.wrap(0, 1, 0))
    }
}
