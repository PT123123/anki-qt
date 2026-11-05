/* C ABI of the native card layout kernel (anki_native_layout).
 *
 * The kernel takes a Card IR document and lays it out for a given width.
 * The IR is the single source of truth: no HTML, no CSS, no browser.
 *
 * All functions are thread safe as long as the caller does not share the same
 * IR buffer across concurrent calls.
 */

#ifndef ANKI_IR_LAYOUT_H
#define ANKI_IR_LAYOUT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Status codes. */
#define IR_LAYOUT_OK 0
#define IR_LAYOUT_ERR_JSON 1        /* the document is not valid IR json */
#define IR_LAYOUT_ERR_VERSION 2     /* the IR version is not supported */
#define IR_LAYOUT_ERR_FRAME 3       /* no such side / variant */
#define IR_LAYOUT_ERR_LAYOUT 4      /* the layout engine failed */
#define IR_LAYOUT_ERR_BUFFER 5      /* the output buffer is too small */

/* Node type discriminants handed to the measure callback. */
#define IR_NODE_UNKNOWN 0
#define IR_NODE_TEXT 1
#define IR_NODE_BOX 2
#define IR_NODE_IMAGE 3
#define IR_NODE_SVG 4
#define IR_NODE_RUBY 5
#define IR_NODE_AUDIO 6
#define IR_NODE_CLOZE 7
#define IR_NODE_INPUT 8
#define IR_NODE_BREAK 9

/* One node's absolute rect, in CSS pixels relative to the card content box. */
typedef struct IrNodeRect {
    int64_t ir_id;
    float x;
    float y;
    float w;
    float h;
} IrNodeRect;

/* A measured size. */
typedef struct IrSize {
    float width;
    float height;
} IrSize;

/* Host measurement callback.
 *
 * available_width / available_height are negative when the layout algorithm
 * did not constrain that axis. The host measures the text with the font it
 * will actually use and returns the resulting size.
 */
typedef IrSize (*IrMeasureFn)(void* user_data,
                               int64_t ir_id,
                               int32_t node_type,
                               const char* text,
                               float available_width,
                               float available_height);

/* Lays out one frame and writes the absolute rect of every node.
 *
 * out_rects may be NULL, in which case only the required count is written to
 * out_count. The returned rects are ordered by ir_id.
 */
int32_t ir_layout_compute(const uint8_t* ir_json,
                          size_t ir_json_len,
                          const char* side,
                          const char* variant,
                          float width,
                          float scale,
                          IrNodeRect* out_rects,
                          size_t out_rects_cap,
                          size_t* out_count);

/* Same, but the platform measures the leaves. */
int32_t ir_layout_compute_measured(const uint8_t* ir_json,
                                    size_t ir_json_len,
                                    const char* side,
                                    const char* variant,
                                    float width,
                                    float scale,
                                    IrMeasureFn measure,
                                    void* user_data,
                                    IrNodeRect* out_rects,
                                    size_t out_rects_cap,
                                    size_t* out_count);

/* The number of nodes a frame has, so the caller can size its buffer. */
int32_t ir_layout_node_count(const uint8_t* ir_json,
                              size_t ir_json_len,
                              const char* side,
                              const char* variant,
                              size_t* out_count);

#ifdef __cplusplus
}
#endif

#endif /* ANKI_IR_LAYOUT_H */
