package app.phantom.mobile.ui.theme

import androidx.compose.material3.Typography
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import app.phantom.mobile.R

/**
 * Типографика PHANTOM. Интерфейс набран системным шрифтом (Roboto) в обычном регистре — так он
 * читается с первого взгляда и уважает системный масштаб текста. Моноширинный IBM Plex Mono — только
 * для технических значений (ссылки, логи, заголовки запросов), Bebas Neue — только для логотипа
 * (у неё одно начертание, `FontWeight.Bold` к [Display] не применять).
 */
object PhantomType {
    val Mono: FontFamily = FontFamily(
        Font(R.font.ibm_plex_mono_regular, FontWeight.Normal),
        Font(R.font.ibm_plex_mono_medium, FontWeight.Medium),
    )

    val Display: FontFamily = FontFamily(
        Font(R.font.bebas_neue_regular, FontWeight.Normal),
    )

    /** Словесный знак на главном экране. */
    val wordmark: TextStyle = TextStyle(
        fontFamily = Display,
        fontWeight = FontWeight.Normal,
        fontSize = 30.sp,
        letterSpacing = 0.08.em,
    )

    /** Технический текст: ссылки, строки лога, значения заголовков. */
    val code: TextStyle = TextStyle(
        fontFamily = Mono,
        fontWeight = FontWeight.Normal,
        fontSize = 12.sp,
        lineHeight = 17.sp,
    )
}

private val base = Typography()

/** Шкала Material 3 с чуть более плотными заголовками — экраны здесь рабочие, не журнальные. */
internal val PhantomTypography: Typography = base.copy(
    headlineMedium = base.headlineMedium.copy(fontWeight = FontWeight.SemiBold),
    headlineSmall = base.headlineSmall.copy(fontWeight = FontWeight.SemiBold),
    titleLarge = base.titleLarge.copy(fontWeight = FontWeight.SemiBold),
    titleMedium = base.titleMedium.copy(fontWeight = FontWeight.SemiBold),
    titleSmall = base.titleSmall.copy(fontWeight = FontWeight.SemiBold),
    labelLarge = base.labelLarge.copy(fontWeight = FontWeight.SemiBold),
)
