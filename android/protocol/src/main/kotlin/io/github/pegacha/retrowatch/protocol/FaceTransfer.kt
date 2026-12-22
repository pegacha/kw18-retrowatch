package io.github.pegacha.retrowatch.protocol

/**
 * Sending a face to RetroWatch (from version 31): commands 79 to 7D, as the RetroWatch README
 * lists them. The face goes into the watch's spare flash slot and is drawn once all of it has
 * arrived and checked out; a transfer cut short leaves the face before it.
 */
object FaceTransfer {
    const val FIRST_VERSION = 31

    private const val BEGIN = 0x79
    private const val DATA = 0x7A
    private const val END = 0x7B
    private const val INFO = 0x7C
    private const val RESET = 0x7D
    const val CHUNK = 16

    /** `79 size(4)`: starts the transfer; again for the progress of erasing the slot. */
    fun begin(size: Int): ByteArray = packet(BEGIN, size, size shr 8, size shr 16, size shr 24)

    /** `7A offset(3)` and up to 16 bytes, from [offset] on; the last packet padded. */
    fun data(face: ByteArray, offset: Int): ByteArray {
        val packet = ByteArray(WatchCommands.PACKET_SIZE)
        packet[0] = DATA.toByte()
        packet[1] = offset.toByte()
        packet[2] = (offset shr 8).toByte()
        packet[3] = (offset shr 16).toByte()
        face.copyInto(packet, 4, offset, minOf(offset + CHUNK, face.size))
        return packet
    }

    /** Every data packet of [face] from [offset] on. */
    fun dataFrom(face: ByteArray, offset: Int): List<ByteArray> =
        (offset until face.size step CHUNK).map { data(face, it) }

    fun finish(): ByteArray = packet(END)

    fun info(): ByteArray = packet(INFO)

    /** Back to the built-in face. */
    fun useBuiltIn(): ByteArray = packet(RESET)

    private fun packet(vararg bytes: Int): ByteArray {
        val packet = ByteArray(WatchCommands.PACKET_SIZE)
        bytes.forEachIndexed { i, b -> packet[i] = b.toByte() }
        return packet
    }

    /** The watch's answers to these commands, or null for any other packet. */
    fun parse(packet: ByteArray): WatchReply? {
        if (packet.size < 2) return null
        val opcode = packet[0].toInt() and 0xFF
        fun byte(i: Int) = if (i < packet.size) packet[i].toInt() and 0xFF else 0
        return when (opcode) {
            BEGIN -> WatchReply.FaceProgress(error = byte(1), erased = byte(2), needed = byte(3))
            DATA or Opcode.FAILURE_FLAG -> WatchReply.FaceDataRefused(error = byte(1), next = byte(2) or (byte(3) shl 8) or (byte(4) shl 16))
            END -> WatchReply.FaceResult(byte(1))
            INFO -> WatchReply.FaceInUse(custom = byte(1) == 1)
            RESET -> WatchReply.BuiltInFaceResult(error = byte(1))
            else -> null
        }
    }

    /** What a [WatchReply.FaceResult] or [WatchReply.FaceProgress] error means. */
    fun describe(error: Int): String = when (error) {
        0 -> "done"
        1 -> "the face is too big for the watch"
        2 -> "the battery is below 20 %"
        3 -> "the watch's flash didn't take it"
        4 -> "bytes came out of order"
        5 -> "some of the face didn't arrive"
        in 6..10 -> "the watch refused the face (check ${error - 6})"
        else -> "error $error"
    }
}
