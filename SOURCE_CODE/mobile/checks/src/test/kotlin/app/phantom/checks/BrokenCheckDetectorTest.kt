package app.phantom.checks

import app.phantom.coreapi.CheckOutcome
import app.phantom.coreapi.Verdict
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class BrokenCheckDetectorTest {
    private fun o(v: Verdict) = CheckOutcome(v, "", 200, null)

    @Test fun allUnknownIsBroken() = assertTrue(BrokenCheckDetector.isBroken(List(5) { o(Verdict.UNKNOWN) }))
    @Test fun twoAnswersNotEnough() = assertFalse(BrokenCheckDetector.isBroken(List(2) { o(Verdict.UNKNOWN) }))
    @Test fun unreachableDoesNotCountAsAnswered() =
        assertFalse(BrokenCheckDetector.isBroken(List(2) { o(Verdict.UNKNOWN) } + List(5) { o(Verdict.UNREACHABLE) }))
    @Test fun mixedIsHealthy() = assertFalse(BrokenCheckDetector.isBroken(List(3) { o(Verdict.UNKNOWN) } + List(2) { o(Verdict.OK) }))

    // Boundaries: exactly 3 answered, exactly 80 %.
    @Test fun threeUnknownIsBroken() = assertTrue(BrokenCheckDetector.isBroken(List(3) { o(Verdict.UNKNOWN) }))
    @Test fun exactlyEightyPercentIsBroken() =
        assertTrue(BrokenCheckDetector.isBroken(List(4) { o(Verdict.UNKNOWN) } + o(Verdict.REGION_BLOCKED)))
    @Test fun emptyIsHealthy() = assertFalse(BrokenCheckDetector.isBroken(emptyList()))
}
