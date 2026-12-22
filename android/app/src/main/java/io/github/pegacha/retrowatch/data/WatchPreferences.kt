package io.github.pegacha.retrowatch.data

import android.content.Context
import androidx.core.content.edit
import io.github.pegacha.retrowatch.weather.Place

/** Remembers which watch the user paired with, and where to fetch the weather for. */
class WatchPreferences(context: Context) {

    private val preferences = context.getSharedPreferences("watch", Context.MODE_PRIVATE)

    var savedWatchAddress: String?
        get() = preferences.getString(KEY_ADDRESS, null)
        set(value) = preferences.edit { putString(KEY_ADDRESS, value) }

    /** The version of the firmware the watch ran when it last said, or null. */
    var lastFirmwareVersion: Int?
        get() = if (preferences.contains(KEY_FIRMWARE)) preferences.getInt(KEY_FIRMWARE, 0) else null
        set(value) = preferences.edit { if (value == null) remove(KEY_FIRMWARE) else putInt(KEY_FIRMWARE, value) }

    var weatherPlace: Place?
        get() {
            val latitude = preferences.getString(KEY_LATITUDE, null)?.toDoubleOrNull() ?: return null
            val longitude = preferences.getString(KEY_LONGITUDE, null)?.toDoubleOrNull() ?: return null
            return Place(
                latitude = latitude,
                longitude = longitude,
                city = preferences.getString(KEY_CITY, "").orEmpty(),
                countryCode = preferences.getString(KEY_COUNTRY, "").orEmpty(),
            )
        }
        set(value) = preferences.edit {
            putString(KEY_LATITUDE, value?.latitude?.toString())
            putString(KEY_LONGITUDE, value?.longitude?.toString())
            putString(KEY_CITY, value?.city)
            putString(KEY_COUNTRY, value?.countryCode)
        }

    private companion object {
        const val KEY_ADDRESS = "address"
        const val KEY_FIRMWARE = "firmware_version"
        const val KEY_LATITUDE = "weather_latitude"
        const val KEY_LONGITUDE = "weather_longitude"
        const val KEY_CITY = "weather_city"
        const val KEY_COUNTRY = "weather_country"
    }
}
