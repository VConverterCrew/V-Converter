package com.vconvertercrew.vconverter

import com.vconvertercrew.vconverter.engines.codename.CodenamePsychScriptContext
import com.vconvertercrew.vconverter.engines.codename.CodenameScope
import com.vconvertercrew.vconverter.engines.codename.CodenameScriptTarget
import com.vconvertercrew.vconverter.engines.codename.CodenameToPsychLua
import com.vconvertercrew.vconverter.convert.reverse.HxcToPsych
import com.vconvertercrew.vconverter.convert.script.HaxeToLua
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class HaxeToLuaTest {
    private val stage = """
        import funkin.play.stage.Stage;
        import funkin.graphics.FunkinSprite;
        class ClubStage extends Stage
        {
          var sayori:FunkinSprite;
          function new() { super('club'); }
          override function buildStage()
          {
            super.buildStage();
            sayori = FunkinSprite.createSparrow(100, 200, 'club/sayori');
            sayori.animation.addByPrefix('idle', 'Sayori Idle', 24, false);
            add(sayori);
          }
          override function onBeatHit(event:SongTimeScriptEvent)
          {
            super.onBeatHit(event);
            if (event.beat % 2 == 0) sayori.animation.play('idle', true);
          }
        }
    """.trimIndent()

    @Test
    fun vsliceClassBecomesPsychLua() {
        if (System.getProperty("vconverter.script.library") == null) {
            val plain = HxcToPsych.toLua(HxcToPsych.convert("ClubStage.hxc", stage), stage, "ClubStage.hxc")
            assertEquals("stages/club.hx", plain.files.single().path)
            return
        }
        assertTrue(HaxeToLua.available)
        val result = HxcToPsych.toLua(HxcToPsych.convert("ClubStage.hxc", stage), stage, "ClubStage.hxc")
        val file = result.files.single()
        assertEquals("stages/club.lua", file.path)
        assertTrue(file.content.contains("makeAnimatedLuaSprite('sayori', 'club/sayori', 100, 200)"))
        assertTrue(file.content.contains("function onBeatHit()"))
        assertTrue(file.content.contains("playAnim('sayori', 'idle', true)"))
        assertTrue(result.notes.first().startsWith("Converted to Psych Lua"))
    }

    @Test
    fun codenameScriptBecomesPsychLua() {
        val source = """
            function beatHit(curBeat:Int) {
                if (curBeat % 4 == 0) FlxG.camera.zoom += 0.015;
            }
        """.trimIndent()
        val target = CodenameScriptTarget(CodenameScope.SONG, "test")
        val lua = CodenameToPsychLua.convert("data/test/zoom.hx", "zoom.hx", source, target, CodenamePsychScriptContext())
        if (System.getProperty("vconverter.script.library") == null) {
            assertNull(lua)
            return
        }
        assertEquals("data/test/zoom.lua", lua!!.first)
        assertTrue(lua.second.source.contains("function onBeatHit()"))
        assertTrue(lua.second.source.contains("setProperty('camGame.zoom', getProperty('camGame.zoom') + 0.015)"))
        assertNull(CodenameToPsychLua.convert("stages/extensions/x.hx", "x.hx", source, target, CodenamePsychScriptContext()))
    }

    @Test
    fun stageLayersReachTheLuaScript() {
        if (!HaxeToLua.available) return
        val source = stage.replace("add(sayori);", "sayori.zIndex = 150;\n    add(sayori);\n    refresh();")
        val lua = HxcToPsych.convertFixed("ClubStage.hxc", source) { if (it == "club") mapOf("sky" to 10, "dadGroup" to 120) else null }
        val text = lua.files.single().content
        assertTrue(text.contains("local hx_z = {dadGroup = 120, sky = 10}"))
        assertTrue(text.contains("hx_z['sayori'] = 150"))
        assertTrue(text.contains("hx_refresh()"))
    }

    @Test
    fun missingClassesAreRemovedInsteadOfBreakingTheScript() {
        if (!HaxeToLua.available) return
        val source = stage.replace("add(sayori);", "add(sayori);\n    var rain = new RuntimeRainShader();\n    rain.scale = 2;\n    sayori.shader = rain;")
        val result = HxcToPsych.convertFixed("ClubStage.hxc", source)
        val text = result.files.single().content
        assertTrue(!text.contains("rain") && !text.contains("runHaxeCode"))
        assertTrue(result.notes.any { it.contains("RuntimeRainShader doesn't exist in Psych") })
    }

    @Test
    fun codenameCharacterScriptFindsItsCharacter() {
        if (!HaxeToLua.available) return
        val target = CodenameScriptTarget(CodenameScope.CHARACTER, "bob")
        val lua = CodenameToPsychLua.convert("characters/bob.hx", "bob.hx", "function beatHit(b) { playAnim('hey', true); }", target, CodenamePsychScriptContext())
        assertTrue(lua!!.second.source.contains("playAnim(hx_self, 'hey', true)"))
        assertTrue(lua.second.source.contains("getProperty('dad.curCharacter') == 'bob'"))
    }
}
