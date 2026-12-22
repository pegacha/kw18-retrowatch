package io.github.pegacha.retrowatch.weather

/** Where to fetch the weather for. Coordinates are rounded to about 1 km before they are stored or sent. */
data class Place(
    val latitude: Double,
    val longitude: Double,
    val city: String,
    /** ISO 3166 code such as "PT", or empty when the phone couldn't tell. */
    val countryCode: String,
) {
    /** Within the same town, more or less. */
    fun isNear(other: Place): Boolean =
        distanceKm(latitude, longitude, other.latitude, other.longitude) < SAME_TOWN_KM

    private companion object {
        const val SAME_TOWN_KM = 5.0
    }
}
