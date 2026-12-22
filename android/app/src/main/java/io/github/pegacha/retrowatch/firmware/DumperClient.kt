package io.github.pegacha.retrowatch.firmware

import android.util.Log
import io.github.pegacha.retrowatch.protocol.DumperCommands
import io.github.pegacha.retrowatch.protocol.DumperReply
import io.github.pegacha.retrowatch.protocol.WatchReply
import io.github.pegacha.retrowatch.watch.WatchManager
import java.util.zip.CRC32
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.async
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull

/** What came back for one command. */
sealed interface DumperAnswer<out T> {
    data class Reply<T>(val reply: T) : DumperAnswer<T>

    /** The dumper answered with a failure. */
    data class Refused(val refusal: DumperReply.Refused) : DumperAnswer<Nothing>

    /** No answer in time, or the watch isn't running the dumper. */
    data object NoAnswer : DumperAnswer<Nothing>
}

/** Thrown when the flash can't be read; the message says where and why. */
class FlashReadException(message: String) : Exception(message)

/**
 * Talks to our images (the dumper, RetroWatch) over the watch's command channel, through
 * [WatchManager.sendDumperCommand], which refuses unless the watch is running one of them.
 */
class DumperClient(private val watchManager: WatchManager) {

    suspend fun status() = request<DumperReply.Status>(DumperCommands.status())

    suspend fun chipIds() = request<DumperReply.ChipIds>(DumperCommands.chipIds())

    suspend fun pins() = request<DumperReply.Pins>(DumperCommands.pins())

    suspend fun watchPins(on: Boolean) = request<DumperReply.PinWatch>(DumperCommands.watchPins(on))

    suspend fun i2cScan(sda: Int, scl: Int) =
        request<DumperReply.I2cDevices>(DumperCommands.i2cScan(sda, scl), timeoutMs = I2C_SCAN_TIMEOUT_MS)

    suspend fun i2cRead(sda: Int, scl: Int, device: Int, register: Int, length: Int) =
        request<DumperReply.I2cData>(DumperCommands.i2cRead(sda, scl, device, register, length))

    suspend fun analogRead(start: Int, count: Int) =
        request<DumperReply.AnalogData>(DumperCommands.analogRead(start, count))

    /** The dumper restarts 0.3 s after answering: into the stock firmware once that's restored. */
    suspend fun reboot() = request<DumperReply.RebootAccepted>(DumperCommands.reboot())

    /** Rewrites a sector or two on the watch: allow it a moment more than a plain reply. */
    suspend fun keep() = request<DumperReply.KeepResult>(DumperCommands.keep(), timeoutMs = FLASH_STEP_TIMEOUT_MS)

    suspend fun goBack() = request<DumperReply.GoBackResult>(DumperCommands.goBack(), timeoutMs = FLASH_STEP_TIMEOUT_MS)

    /**
     * Reads [size] bytes of flash from address 0. Each 4 KB piece is streamed, then the dumper's
     * own CRC of that piece is compared with what arrived; a piece that's incomplete or doesn't
     * match is read again, up to [ATTEMPTS] times. [onProgress] gets the bytes read so far.
     */
    suspend fun readFlash(size: Int, onProgress: (Int) -> Unit): ByteArray =
        watchManager.readFast { readPieces(size, onProgress) }
            ?: throw FlashReadException("Something else is being sent or read.")

    private suspend fun readPieces(size: Int, onProgress: (Int) -> Unit): ByteArray {
        val flash = ByteArray(size)
        for (address in 0 until size step PIECE) {
            val piece = readPiece(address) ?: throw FlashReadException("Couldn't read 0x%06X after $ATTEMPTS tries.".format(address))
            piece.copyInto(flash, address)
            onProgress(minOf(address + PIECE, size))
        }
        return flash
    }

    private suspend fun readPiece(address: Int): ByteArray? {
        repeat(ATTEMPTS) { attempt ->
            val piece = streamPiece(address)
            if (piece == null) {
                Log.w(TAG, "0x%06X: incomplete (try %d)".format(address, attempt + 1))
                return@repeat
            }
            val answer = request<DumperReply.FlashCrc>(DumperCommands.flashCrc(address, PIECE)) { it.address == address }
            val expected = (answer as? DumperAnswer.Reply)?.reply?.crc
            val actual = CRC32().apply { update(piece) }.value.toInt()
            if (expected == actual) return piece
            Log.w(TAG, "0x%06X: CRC %08X, watch says %s (try %d)".format(address, actual, expected?.let { "%08X".format(it) }, attempt + 1))
        }
        return null
    }

    /** Asks for one piece and collects its 256 packets, or returns null if some never come. */
    private suspend fun streamPiece(address: Int): ByteArray? = coroutineScope {
        val piece = ByteArray(PIECE)
        val received = BooleanArray(BLOCKS_PER_PIECE)
        var count = 0

        val collector = launch(start = CoroutineStart.UNDISPATCHED) {
            watchManager.replies.first { reply ->
                val data = reply as? DumperReply.FlashData
                val offset = data?.let { it.address - address } ?: -1
                if (data != null && offset in 0 until PIECE && !received[offset / DumperCommands.READ_BLOCK]) {
                    data.data.copyInto(piece, offset)
                    received[offset / DumperCommands.READ_BLOCK] = true
                    count++
                }
                count == BLOCKS_PER_PIECE
            }
        }
        if (!watchManager.sendDumperCommand(DumperCommands.readFlash(address, BLOCKS_PER_PIECE))) {
            collector.cancel()
            return@coroutineScope null
        }
        val finished = withTimeoutOrNull(PIECE_TIMEOUT_MS) { collector.join() } != null
        collector.cancel()
        if (finished && count == BLOCKS_PER_PIECE) piece else null
    }

    /**
     * Sends [packet] and waits for the reply of type [T] that [matches], or for the dumper's
     * refusal of the same opcode.
     */
    private suspend inline fun <reified T : WatchReply> request(
        packet: ByteArray,
        timeoutMs: Long = TIMEOUT_MS,
        crossinline matches: (T) -> Boolean = { true },
    ): DumperAnswer<T> = coroutineScope {
        val opcode = packet[0].toInt() and 0xFF
        val answer = async(start = CoroutineStart.UNDISPATCHED) {
            watchManager.replies.first { reply ->
                (reply is T && matches(reply)) || (reply is DumperReply.Refused && reply.opcode == opcode)
            }
        }
        if (!watchManager.sendDumperCommand(packet)) {
            answer.cancel()
            return@coroutineScope DumperAnswer.NoAnswer
        }
        when (val reply = withTimeoutOrNull(timeoutMs) { answer.await() }) {
            null -> {
                answer.cancel()
                DumperAnswer.NoAnswer
            }
            is DumperReply.Refused -> DumperAnswer.Refused(reply)
            else -> DumperAnswer.Reply(reply as T)
        }
    }

    private companion object {
        const val TAG = "DumperClient"
        const val PIECE = DumperCommands.MAX_READ_BLOCKS * DumperCommands.READ_BLOCK
        const val BLOCKS_PER_PIECE = DumperCommands.MAX_READ_BLOCKS
        const val ATTEMPTS = 4
        const val TIMEOUT_MS = 3_000L
        const val FLASH_STEP_TIMEOUT_MS = 6_000L
        const val PIECE_TIMEOUT_MS = 10_000L
        /** A scan tries 112 addresses at about 100 kHz, longer if a line is stuck. */
        const val I2C_SCAN_TIMEOUT_MS = 8_000L
    }
}
