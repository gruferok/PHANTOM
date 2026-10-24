package app.phantom.mobile.ui.theme

import org.junit.Assert.*
import org.junit.Test

class PhantomColorsTest {
    @Test fun schemeUsesBrandTokens() {
        assertEquals(PhantomColors.Void, PhantomColorScheme.background)
        assertEquals(PhantomColors.Void, PhantomColorScheme.surface)
        assertEquals(PhantomColors.Deep, PhantomColorScheme.surfaceContainer)
        assertEquals(PhantomColors.Pink, PhantomColorScheme.primary)
        assertEquals(PhantomColors.Border, PhantomColorScheme.outlineVariant)
        assertEquals(PhantomColors.White, PhantomColorScheme.onBackground)
    }
    @Test fun noLightBackgroundAnywhere() {
        // яркость любого фонового токена схемы ниже 0.1 — светлого фона не бывает
        listOf(PhantomColorScheme.background, PhantomColorScheme.surface, PhantomColorScheme.surfaceContainer,
               PhantomColorScheme.surfaceContainerHigh, PhantomColorScheme.surfaceContainerHighest, PhantomColorScheme.surfaceVariant)
            .forEach { assertTrue("$it is too light", it.luminance() < 0.1f) }
    }
    @Test fun secondaryTextIsReadable() {
        // вторичный текст (подписи, пояснения) — контраст к фону не ниже 7:1 (WCAG AAA)
        val bg = PhantomColorScheme.background.luminance()
        val fg = PhantomColorScheme.onSurfaceVariant.luminance()
        assertTrue((fg + 0.05f) / (bg + 0.05f) >= 7f)
    }
    @Test fun errorIsNotTheBrandAccent() {
        // ошибку не должно быть можно спутать с фирменным розовым акцентом
        assertNotEquals(PhantomColorScheme.primary, PhantomColorScheme.error)
    }
    @Test fun badgeTonesMapToGuideColors() {
        assertEquals(PhantomColors.GreenLive, badgeColor(BadgeTone.OK))
        assertEquals(PhantomColors.Red, badgeColor(BadgeTone.BLOCKED))
        assertEquals(PhantomColors.Yellow, badgeColor(BadgeTone.UNKNOWN))
        assertEquals(PhantomColors.Gray, badgeColor(BadgeTone.UNREACHABLE))
    }
}
