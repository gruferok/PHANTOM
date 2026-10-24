package app.phantom.service

import android.net.DnsResolver
import android.os.Build
import android.os.CancellationSignal
import android.system.ErrnoException
import androidx.annotation.RequiresApi
import app.phantom.core.phantomcore.ExchangeContext
import app.phantom.core.phantomcore.LocalDNSTransport
import java.net.Inet4Address
import java.net.Inet6Address
import java.net.InetAddress
import java.net.UnknownHostException
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executor
import java.util.concurrent.TimeUnit

/**
 * sing-box's `local` DNS server, answered by Android — libbox's LocalDNSTransport, as the
 * official client implements it. The core's own `local` reads /etc/resolv.conf, which Android
 * does not have, and then asks localhost:53: no server domain resolved and the VPN carried
 * nothing. The app is excluded from its own VPN, so the process's default network — what a null
 * network means to [DnsResolver] and [InetAddress] — is the physical one, VPN up or not.
 *
 * Every wait also ends when the core abandons the query (a cancelled [DnsResolver] query never
 * calls back), so a timed-out lookup cannot pin the thread the core called in on.
 */
internal class LocalResolver : LocalDNSTransport {

    override fun raw(): Boolean = Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q

    @RequiresApi(Build.VERSION_CODES.Q)
    override fun exchange(ctx: ExchangeContext, message: ByteArray) {
        val done = CountDownLatch(1)
        val signal = CancellationSignal()
        ctx.onCancel {
            signal.cancel()
            done.countDown()
        }
        try {
            DnsResolver.getInstance().rawQuery(
                null,
                message,
                DnsResolver.FLAG_NO_RETRY,
                DIRECT,
                signal,
                object : DnsResolver.Callback<ByteArray> {
                    override fun onAnswer(answer: ByteArray, rcode: Int) {
                        if (rcode == 0) ctx.rawSuccess(answer) else ctx.errorCode(rcode)
                        done.countDown()
                    }

                    override fun onError(error: DnsResolver.DnsException) {
                        val cause = error.cause
                        if (cause is ErrnoException) ctx.errnoCode(cause.errno) else ctx.errorCode(RCODE_SERVFAIL)
                        done.countDown()
                    }
                },
            )
        } catch (e: Exception) {
            // rawQuery throws on a message it cannot parse (and the platform has thrown
            // IllegalArgumentException for other reasons). Letting it escape the core's own
            // callback leaves the query unanswered instead of failed, which is how a DNS
            // lookup ends up pinned until something else times out.
            ctx.errorCode(RCODE_SERVFAIL)
            return
        }
        if (!done.await(TIMEOUT_SECONDS, TimeUnit.SECONDS)) ctx.errorCode(RCODE_SERVFAIL)
    }

    /** Android 8–9: no [DnsResolver]; only A/AAAA, through the system resolver. */
    override fun lookup(ctx: ExchangeContext, network: String, domain: String) {
        val addresses = try {
            InetAddress.getAllByName(domain.removeSuffix("."))
        } catch (_: UnknownHostException) {
            ctx.errorCode(RCODE_NXDOMAIN)
            return
        }
        val wanted = addresses.filter {
            when {
                network.endsWith("4") -> it is Inet4Address
                network.endsWith("6") -> it is Inet6Address
                else -> true
            }
        }
        ctx.success(wanted.mapNotNull { it.hostAddress }.joinToString("\n"))
    }

    private companion object {
        const val RCODE_SERVFAIL = 2
        const val RCODE_NXDOMAIN = 3
        const val TIMEOUT_SECONDS = 15L

        /** The callbacks only hand the answer over; any thread will do. */
        val DIRECT = Executor { it.run() }
    }
}
