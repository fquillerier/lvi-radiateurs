#pragma once
// Ancienne clé publique (ECDSA P-256), lue par la CI seulement : la 2.12.3 est encore signée avec le secret GitHub
// LVI_CLE_SIGNATURE, seule clé que les modules en 2.12.2 et avant acceptent. À supprimer à la version suivante.
// Rien de secret ici : une clé publique ne permet que de vérifier.
static const char LVI_CLE_PUBLIQUE[] =
    "-----BEGIN PUBLIC KEY-----\n"
    "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEr0ayN3xc+QGCNIFxRNtp5hBeF32X\n"
    "GjUt7hoa5PGuXR4Klry5jD0wdHG2SsSHe/7BsQ49fngkXwLDJaJJNWQj/w==\n"
    "-----END PUBLIC KEY-----\n";
