package app.phantom.mobile.ui.theme

import android.content.Context
import android.provider.Settings
import androidx.compose.animation.core.CubicBezierEasing

/**
 * Движение PHANTOM — гайд §8: переходы 200-400 мс, кривая для «дорогого»
 * ощущения. [reduced] глушит глитч, пульс статус-точек и скан-линии, когда
 * пользователь включил системное «Отключить анимацию».
 */
object PhantomMotion {
    val Easing = CubicBezierEasing(0.16f, 1f, 0.3f, 1f)
    const val SHORT = 200
    const val LONG = 400

    fun reduced(context: Context): Boolean {
        val scale = Settings.Global.getFloat(
            context.contentResolver,
            Settings.Global.ANIMATOR_DURATION_SCALE,
            1f,
        )
        return scale == 0f
    }
}
