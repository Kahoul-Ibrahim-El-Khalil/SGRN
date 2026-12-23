void setup() {
    http().allowFieldRead("SafetySystems/*").when("plant_reader").allow();
    http().allowFieldRead("OutletQuality/*").when("plant_reader").allow();
    http().allowFieldRead("SafetySystems/*").when("watched_service").allow();
    http().allowFieldRead("OutletQuality/*").when("watched_service").allow();
}

bool plant_reader() {
    return user.authenticated && user.actor_type == "user" &&
           user.organisation == "CIC-Moulins Guelma" && user.domain == "production";
}

bool watched_service() {
    return user.authenticated && user.actor_type == "automated_service" &&
           user.organisation == "CIC-Moulins Guelma";
}
