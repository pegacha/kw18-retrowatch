package io.github.pegacha.retrowatch.protocol

import java.security.MessageDigest
import java.util.zip.CRC32

/** Why an image file can't be sent. The message is shown to the user as it is. */
class InvalidImageException(message: String) : Exception(message)

/**
 * A TLSR8232 firmware image that the watch's update code will accept, checked the way that code
 * checks it (8232 SDK, otaWrite):
 * - "KNLT" at offset 8; the "K" is the boot flag, which the watch sets only once everything checks out;
 * - the size at offset 0x18, equal to the file's length, whose last packet index must equal
 *   size / 16, so the length is never a multiple of 16;
 * - byte 6 = 0x5D, which turns on a CRC-32 over everything before the last 16-byte packet, stored
 *   in that packet's first 4 bytes, together with byte 7 = 0x02: with any other byte 7 the watch
 *   refuses the image at its first packet. The watch can run without the check; the app never
 *   sends an image without it.
 *
 * `firmware/common/pack.py` makes such an image from a build.
 */
class FirmwareImage private constructor(private val bytes: ByteArray) {

    val size: Int get() = bytes.size

    /** True if this is our dumper (its signature is in the image). */
    val isDumper: Boolean get() = indexOf(bytes, DUMPER_SIGNATURE) >= 0

    /** True if this is RetroWatch, our own watch firmware (firmware/retrowatch). */
    val isRetroWatch: Boolean get() = indexOf(bytes, RETROWATCH_SIGNATURE) >= 0

    /** True for any image of ours: each restores the stock firmware first and has an identity block. */
    val isOurs: Boolean get() = isDumper || isRetroWatch

    /** True if the image has a blank or filled identity block for [withIdentity]. */
    val hasIdentityBlock: Boolean get() = indexOf(bytes, IDENTITY_MARKER) >= 0

    /** True for the KW18's stock firmware 2806, byte for byte as firmware/stock has it. */
    val isKnownStock: Boolean get() =
        MessageDigest.getInstance("SHA-256").digest(bytes).joinToString("") { "%02x".format(it) } == STOCK_2806_SHA256

    fun bytes(): ByteArray = bytes.copyOf()

    /**
     * A copy with the dumper's identity block filled in, and the CRC updated to match:
     * the watch's Bluetooth [address] (so the phone finds the dumper where the watch was), and
     * the watch's own [deviceInfoReply] to `0C` with the version replaced by [reportedVersion].
     */
    fun withIdentity(address: String, deviceInfoReply: ByteArray, reportedVersion: Int = DUMPER_VERSION): FirmwareImage {
        val position = indexOf(bytes, IDENTITY_MARKER)
        if (position < 0 || indexOf(bytes, IDENTITY_MARKER, position + 1) >= 0) {
            throw InvalidImageException("The image must hold exactly one identity block.")
        }
        if (deviceInfoReply.size != WatchCommands.PACKET_SIZE || deviceInfoReply[0].toInt() != Opcode.DEVICE_INFO.code) {
            throw InvalidImageException("The watch's device information hasn't been read yet.")
        }
        val addressBytes = parseAddress(address)

        val patched = bytes.copyOf()
        val block = position + IDENTITY_MARKER.size
        patched[block] = 0x01
        // The SDK keeps the address last byte first.
        addressBytes.reversedArray().copyInto(patched, block + 1)
        val info = deviceInfoReply.copyOf()
        info[1] = reportedVersion.toByte()
        info[2] = (reportedVersion shr 8).toByte()
        info.copyInto(patched, block + 7)

        writeLittleEndian(patched, crcOffset(patched.size), telinkCrc32(patched, crcOffset(patched.size)))
        return from(patched)
    }

    companion object {
        /** What the dumper reports as its firmware version; the stock firmware is in the thousands. */
        const val DUMPER_VERSION = WatchFirmware.DUMPER_VERSION

        private const val STOCK_2806_SHA256 = "96a9a5c8d9076f55b0681427260a16bba723262fe9a75991fac1b95b776d11f1"

        private const val CHECK_OFFSET = 6
        private const val CHECK_ENABLED = 0x5D
        private const val CHECK_VERSION_OFFSET = 7
        private const val CHECK_VERSION = 0x02
        private const val SIZE_OFFSET = 0x18
        private val MARKER = "KNLT".toByteArray()
        private val DUMPER_SIGNATURE = "KW18-dumper-".toByteArray()
        private val RETROWATCH_SIGNATURE = "KW18-retro-".toByteArray()
        private val IDENTITY_MARKER = "KW18IDNT".toByteArray()

        /** Returns the image if the watch would accept it, or throws [InvalidImageException] saying why not. */
        fun from(bytes: ByteArray): FirmwareImage {
            if (bytes.size < 0x20 || !bytes.copyOfRange(8, 12).contentEquals(MARKER)) {
                throw InvalidImageException("This isn't a TLSR8232 firmware image (no KNLT marker).")
            }
            val sizeField = readLittleEndian(bytes, SIZE_OFFSET)
            if (sizeField != bytes.size) {
                throw InvalidImageException("The size inside the image ($sizeField) doesn't match the file (${bytes.size}).")
            }
            if (bytes[CHECK_OFFSET].toInt() and 0xFF != CHECK_ENABLED || bytes.size % TelinkOta.DATA_SIZE != 4) {
                throw InvalidImageException("The image has no CRC check. Pack it with firmware/common/pack.py.")
            }
            if (bytes[CHECK_VERSION_OFFSET].toInt() and 0xFF != CHECK_VERSION) {
                throw InvalidImageException("Byte 7 of the image isn't 0x02, so the watch would refuse it. Pack it again with firmware/common/pack.py.")
            }
            val stored = readLittleEndian(bytes, crcOffset(bytes.size))
            if (stored != telinkCrc32(bytes, crcOffset(bytes.size))) {
                throw InvalidImageException("The image's CRC doesn't match: the file is damaged.")
            }
            return FirmwareImage(bytes.copyOf())
        }

        /** zlib's CRC-32 without the final inversion, which is what the watch computes. */
        fun telinkCrc32(bytes: ByteArray, length: Int): Int {
            val crc = CRC32()
            crc.update(bytes, 0, length)
            return crc.value.toInt().inv()
        }

        /** The CRC sits in the last 16-byte packet, which [from] makes sure holds only it. */
        private fun crcOffset(size: Int): Int = size - 4

        private fun parseAddress(address: String): ByteArray {
            val parts = address.split(":")
            if (parts.size != 6) throw InvalidImageException("Not a Bluetooth address: $address")
            return ByteArray(6) { parts[it].toInt(16).toByte() }
        }

        private fun readLittleEndian(bytes: ByteArray, offset: Int): Int =
            (0 until 4).sumOf { (bytes[offset + it].toInt() and 0xFF) shl (8 * it) }

        private fun writeLittleEndian(bytes: ByteArray, offset: Int, value: Int) {
            for (i in 0 until 4) bytes[offset + i] = (value shr (8 * i)).toByte()
        }

        private fun indexOf(bytes: ByteArray, pattern: ByteArray, from: Int = 0): Int {
            for (start in from..bytes.size - pattern.size) {
                if (pattern.indices.all { bytes[start + it] == pattern[it] }) return start
            }
            return -1
        }
    }
}
