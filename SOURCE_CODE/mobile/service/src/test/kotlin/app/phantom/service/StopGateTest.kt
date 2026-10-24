package app.phantom.service

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class StopGateTest {
    @Test fun stopThatCompletesUnderAPendingStartKeepsTheService() {
        val gate = StopGate()
        gate.command(1); gate.startBegan(); gate.startEnded() // running
        gate.command(2)                                       // ACTION_STOP
        gate.command(3); gate.startBegan()                    // ACTION_START right after it
        assertNull("the stop finished while the start is pending", gate.finish())
        assertTrue(gate.active)
        gate.startEnded()                                     // the start runs: nothing to finish
        assertTrue(gate.active)
    }

    @Test fun stopUsesTheLastStartIdSeen() {
        val gate = StopGate()
        gate.command(1); gate.startBegan(); gate.startEnded()
        gate.command(2)
        assertEquals(2, gate.finish())
        assertFalse(gate.active)
        assertNull("finishing twice", gate.finish())
    }

    @Test fun failedStartFinishesOnceItHasEnded() {
        val gate = StopGate()
        gate.command(1); gate.startBegan()
        assertFalse(gate.mayFinish())
        gate.startEnded()
        assertEquals(1, gate.finish())
    }

    @Test fun idleCommandsStopOnlyAnIdleService() {
        val gate = StopGate()
        gate.command(1)
        assertEquals(1, gate.idleStop())
        gate.foreground()
        assertNull(gate.idleStop())
    }

    @Test fun onlyOneStartPendingTellsWhetherANewerStartTakesOver() {
        val gate = StopGate()
        gate.command(1); gate.startBegan()
        assertTrue(gate.onlyOneStartPending())
        gate.command(2); gate.startBegan()
        assertFalse(gate.onlyOneStartPending())
    }
}
