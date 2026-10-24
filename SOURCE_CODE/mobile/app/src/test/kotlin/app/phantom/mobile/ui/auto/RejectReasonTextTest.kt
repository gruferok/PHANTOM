package app.phantom.mobile.ui.auto

import app.phantom.auto.RejectReason
import app.phantom.coreapi.Verdict
import app.phantom.mobile.R
import org.junit.Assert.assertEquals
import org.junit.Test

/** The brief's own scenarios (task 19 step 1), against a fake [RejectStringResolver] carrying
 * literal copies of `strings.xml`'s RU templates — no Android needed to check the *formatting*
 * logic (which reason maps to which template and args); the templates themselves are eyeballed
 * against `strings.xml` at review time. */
class RejectReasonTextTest {

    private val resolver = RejectStringResolver { id, args ->
        val template = when (id) {
            R.string.reject_name -> "отсеян по имени"
            R.string.reject_unreachable -> "недоступен"
            R.string.reject_latency -> "пинг %1\$d > %2\$d мс"
            R.string.reject_exit_country -> "выход %1\$s"
            R.string.reject_exit_unknown -> "страна выхода неизвестна"
            R.string.reject_check -> "%1\$s: %2\$s"
            R.string.reject_check_unknown_word -> "нет вердикта"
            R.string.reject_check_region_blocked_word -> "регион заблокирован"
            R.string.reject_check_unreachable_word -> "проверка недоступна"
            R.string.reject_speed_compare -> "%1\$s < %2\$s Мбит/с"
            R.string.reject_unsupported -> "не поддерживается: %1\$s"
            R.string.reject_check_deleted -> "проверка удалена"
            else -> error("unexpected string id $id")
        }
        String.format(template, *args.toTypedArray())
    }

    @Test fun latency() = assertEquals("пинг 1340 > 800 мс", describeReject(RejectReason.Latency(1340, 800), resolver))

    @Test fun exitCountry() = assertEquals("выход RU", describeReject(RejectReason.ExitCountry("RU"), resolver))

    @Test fun checkRegionBlocked() = assertEquals(
        "Google AI Studio (session): регион заблокирован",
        describeReject(RejectReason.Check("Google AI Studio (session)", Verdict.REGION_BLOCKED), resolver),
    )

    @Test fun checkUnknown() = assertEquals(
        "Google AI Studio (session): нет вердикта",
        describeReject(RejectReason.Check("Google AI Studio (session)", Verdict.UNKNOWN), resolver),
    )

    @Test fun speed() = assertEquals("2.1 < 5 Мбит/с", describeReject(RejectReason.Speed(2.1, 5.0, 0.0, 0.0), resolver))

    @Test fun exitUnknown() = assertEquals("страна выхода неизвестна", describeReject(RejectReason.ExitUnknown, resolver))

    @Test fun unreachable() = assertEquals("недоступен", describeReject(RejectReason.Unreachable, resolver))

    @Test fun name() = assertEquals("отсеян по имени", describeReject(RejectReason.Name("(?i)авто"), resolver))
}
