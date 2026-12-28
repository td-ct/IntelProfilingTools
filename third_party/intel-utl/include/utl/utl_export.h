
#ifndef UTL_EXPORT_H
#define UTL_EXPORT_H

#ifdef UTL_STATIC_DEFINE
#  define UTL_EXPORT
#  define UTL_NO_EXPORT
#else
#  ifndef UTL_EXPORT
#    ifdef unified_telemetry_EXPORTS
        /* We are building this library */
#      define UTL_EXPORT __declspec(dllexport)
#    else
        /* We are using this library */
#      define UTL_EXPORT __declspec(dllimport)
#    endif
#  endif

#  ifndef UTL_NO_EXPORT
#    define UTL_NO_EXPORT
#  endif
#endif

#ifndef UTL_DEPRECATED
#  define UTL_DEPRECATED
#endif

#ifndef UTL_DEPRECATED_EXPORT
#  define UTL_DEPRECATED_EXPORT UTL_EXPORT UTL_DEPRECATED
#endif

#ifndef UTL_DEPRECATED_NO_EXPORT
#  define UTL_DEPRECATED_NO_EXPORT UTL_NO_EXPORT UTL_DEPRECATED
#endif

/* NOLINTNEXTLINE(readability-avoid-unconditional-preprocessor-if) */
#if 0 /* DEFINE_NO_DEPRECATED */
#  ifndef UTL_NO_DEPRECATED
#    define UTL_NO_DEPRECATED
#  endif
#endif

#endif /* UTL_EXPORT_H */
