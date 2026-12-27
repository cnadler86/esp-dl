#pragma once

#include "dl_cls_base.hpp"
#include "imagenet_cls_postprocessor.hpp"
#include <string>

namespace imagenet_cls {

class MobileNetV2 : public dl::cls::ClsImpl {
public:
    static constexpr int default_topk = 5;
    static constexpr float default_score_thr = std::numeric_limits<float>::lowest();
    MobileNetV2(const char *model_name, int topk, float score_thr, bool direct_vfs_path = false);
};

} // namespace imagenet_cls

class ImageNetCls : public dl::cls::ClsWrapper {
public:
    typedef enum { MOBILENETV2_S8_V1 } model_type_t;
    ImageNetCls(model_type_t model_type = static_cast<model_type_t>(CONFIG_DEFAULT_IMAGENET_CLS_MODEL),
                bool lazy_load = false);
    ImageNetCls(const char *model_path,
                int topk = imagenet_cls::MobileNetV2::default_topk,
                float score_thr = imagenet_cls::MobileNetV2::default_score_thr,
                bool lazy_load = false);

private:
    void load_model() override;

    model_type_t m_model_type;
    std::string m_model_path;
};
