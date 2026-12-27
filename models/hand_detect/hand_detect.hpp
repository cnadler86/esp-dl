#pragma once
#include "dl_detect_base.hpp"
#include "dl_detect_espdet_postprocessor.hpp"
#include <string>

namespace hand_detect {
class ESPDet : public dl::detect::DetectImpl {
public:
    static constexpr float default_score_thr = 0.25;
    static constexpr float default_nms_thr = 0.5;
    ESPDet(const char *model_name, float score_thr, float nms_thr, bool direct_vfs_path = false);
};
} // namespace hand_detect

class HandDetect : public dl::detect::DetectWrapper {
public:
    typedef enum {
        ESPDET_PICO_224_224_HAND,
    } model_type_t;
    HandDetect(model_type_t model_type = static_cast<model_type_t>(CONFIG_DEFAULT_HAND_DETECT_MODEL),
               bool lazy_load = false);
    HandDetect(const char *model_path,
               float score_thr = hand_detect::ESPDet::default_score_thr,
               float nms_thr = hand_detect::ESPDet::default_nms_thr,
               bool lazy_load = false);

private:
    void load_model() override;
    model_type_t m_model_type;
    std::string m_model_path;
};
