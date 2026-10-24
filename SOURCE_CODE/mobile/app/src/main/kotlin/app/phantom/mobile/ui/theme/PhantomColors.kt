package app.phantom.mobile.ui.theme

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance as composeLuminance

/**
 * Палитра PHANTOM. Тёмная тема с фирменным розовым акцентом; поверхности чуть светлее фона, чтобы
 * карточки читались без рамок, вторичный текст ([Gray]) — с контрастом не ниже 7:1 к фону.
 * Произвольных цветов вне этого списка не вводить.
 */
object PhantomColors {
    /** Фон экранов. */
    val Void = Color(0xFF0B0B0F)
    /** Карточки, строки списков. */
    val Deep = Color(0xFF15151B)
    /** Листы, диалоги, поднятые контейнеры. */
    val Surface = Color(0xFF1C1C24)
    /** Поля ввода, чипы, дорожки индикаторов. */
    val Layer = Color(0xFF26262F)
    /** Тонкие разделители и рамки карточек. */
    val Border = Color(0xFF2E2E3A)

    val Pink = Color(0xFFFF3D7F)
    val Pink2 = Color(0xFFC0145A)
    val PinkGlow = Color(0x40FF3D7F)
    /** Непрозрачная тёмно-розовая подложка: выбранный чип, индикатор вкладки, иконка в плитке. */
    val PinkDim = Color(0xFF3B1627)
    val PinkLight = Color(0xFFFFB0C8)

    val White = Color(0xFFF5F0F0)
    /** Вторичный текст: подписи, пояснения. */
    val Gray = Color(0xFFA3A3B3)
    /** Неактивное, плейсхолдеры, рамки полей. */
    val Gray2 = Color(0xFF5C5C6E)

    val GreenLive = Color(0xFF22C55E)
    val Yellow = Color(0xFFEAB308)
    /** Ошибки и блокировки — отдельно от фирменного розового, чтобы ошибку не путали с акцентом. */
    val Red = Color(0xFFFF5C5C)

    val all: List<Color> = listOf(
        Void, Deep, Surface, Layer, Border,
        Pink, Pink2, PinkGlow, PinkDim, PinkLight,
        White, Gray, Gray2, GreenLive, Yellow, Red,
    )
}

/**
 * Реэкспорт [androidx.compose.ui.graphics.luminance] в пакет темы, чтобы
 * `color.luminance()` резолвился в тестах темы без отдельного импорта из
 * androidx.compose.ui.graphics (см. PhantomColorsTest.noLightBackgroundAnywhere).
 */
fun Color.luminance(): Float = this.composeLuminance()
