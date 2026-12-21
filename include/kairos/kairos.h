/* Kairos C API: phase-aware GPU clock control for inference engines.
 *
 * An engine calls kairos_on_batch() before each batch it runs. Kairos keeps
 * the driver default clock for prefill (many tokens), and locks the
 * calibrated decode clock for decode (one or few tokens).
 *
 *   kairos_t* k = NULL;
 *   if (kairos_open(0, &k) != KAIROS_ERROR) {
 *       ...  kairos_on_batch(k, n_tokens);  before every batch
 *       ...  kairos_on_idle(k);             when a request is done
 *       kairos_close(k);                    resets the clock
 *   }
 *
 * A handle is not thread-safe: call it from one thread, or protect it.
 */

 #ifndef KAIROS_H
 #define KAIROS_H

 #ifdef __cplusplus
 extern "C" {
#endif

/* Exported from a shared library (kairos.dll / libkairos.so). */
#if defined(_WIN32)
#   if defined(KAIROS_BUILD_SHARED)
#    define KAIROS_API __declspec(dllexport)
#  elif defined(KAIROS_USE_SHARED)
#    define KAIROS_API __declspec(dllimport)
#  else
#    define KAIROS_API
#  endif
#else
#  define KAIROS_API __attribute__((visibility("default")))
#endif

/* One Kairos instance for one GPU. The fields are private. */
typedef struct kairos_handle kairos_t;

typedef enum kairos_status {
    KAIROS_OK = 0,              /* ready, with a calibrated decode clock         */
    KAIROS_NOT_CALIBRATED = 1, /* ready, but decode keeps the driver default: run "kairos calibrate" */
    KAIROS_BUSY = 2,           /* another Kairos process controls this GPU      */
    KAIROS_ERROR = 3           /* see kairos_last_error()                       */
} kairos_status;

/* Opens Kairos for one GPU: starts NVML, takes the owner lock, recovers a
 * lock left by a stopped Kairos, and reads the calibration.
 * On KAIROS_OK and KAIROS_NOT_CALIBRATED, *out is a valid handle.
 * On KAIROS_BUSY and KAIROS_ERROR, *out is NULL. */
KAIROS_API kairos_status kairos_open(int gpu_index, kairos_t** out);

/* As kairos_open(), for one model: uses the calibration of this model, else
 * the one for any model. model is how llama.cpp describes it, the text of
 * llama_model_desc() and of "model_type" in llama-bench, for example
 * "qwen2 1.5B Q4_K - Medium". NULL or "" is the same as kairos_open(). */
KAIROS_API kairos_status kairos_open_model(int gpu_index, const char* model, kairos_t** out);

/* Call before each batch. n_tokens is the number of tokens in the batch. */
KAIROS_API void kairos_on_batch(kairos_t* k, int n_tokens);

/* Call when a request is complete: resets the clock to the driver default. */
KAIROS_API void kairos_on_idle(kairos_t* k);

/* Resets the clock, releases the GPU and frees the handle. NULL is allowed. */
KAIROS_API void kairos_close(kairos_t* k);

/* The decode clock in MHz, or 0 if not calibrated. */
KAIROS_API int kairos_decode_mhz(const kairos_t* k);

/* Clock changes that failed (Kairos continues after a failure). */
KAIROS_API int kairos_errors(const kairos_t* k);

/* Why the last kairos_open() on this thread failed, for example
 * "error[KRS-301]: another Kairos process controls this GPU". */
KAIROS_API const char* kairos_last_error(void);

/* "0.1.0" */
KAIROS_API const char* kairos_version(void);

#ifdef __cplusplus
}
#endif

#endif /* KAIROS_H */
