/*
 * zipfile.h - lecture d'un jeu dans une archive .zip
 */
#ifndef ZIPFILE_H
#define ZIPFILE_H

#ifdef __cplusplus
extern "C" {
#endif

/* extrait le premier fichier de l'archive dont l'extension est dans exts
 * (liste terminée par NULL, ex. ".sfc") ; renvoie un tampon malloc() d'au
 * moins min_alloc octets (complété de zéros), sa taille utile dans *size et
 * le nom du fichier dans name ; NULL en cas d'échec */
unsigned char *zip_extract_first(const char *zip_path, const char *const *exts,
				 long min_alloc, long *size,
				 char *name, int name_size);

#ifdef __cplusplus
}
#endif

#endif
