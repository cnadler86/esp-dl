#include "human_face_recognition.hpp"
#include <filesystem>

#if CONFIG_HUMAN_FACE_FEAT_MODEL_IN_FLASH_RODATA
extern const uint8_t human_face_feat_espdl[] asm("_binary_human_face_feat_espdl_start");
static const char *path = (const char *)human_face_feat_espdl;
#elif CONFIG_HUMAN_FACE_FEAT_MODEL_IN_FLASH_PARTITION
static const char *path = "human_face_feat";
#else
#if !defined(CONFIG_BSP_SD_MOUNT_POINT)
#define CONFIG_BSP_SD_MOUNT_POINT "/models"
#endif
#endif

namespace human_face_recognition {

MFN::MFN(const char *model_name, bool direct_vfs_path)
{
    if (direct_vfs_path) {
        m_model = new dl::Model(model_name, fbs::MODEL_LOCATION_IN_SDCARD);
    } else {
#if !CONFIG_HUMAN_FACE_FEAT_MODEL_IN_SDCARD
        m_model =
            new dl::Model(path, model_name, static_cast<fbs::model_location_type_t>(CONFIG_HUMAN_FACE_FEAT_MODEL_LOCATION));
#else
        auto sd_path =
            std::filesystem::path(CONFIG_BSP_SD_MOUNT_POINT) / CONFIG_HUMAN_FACE_FEAT_MODEL_SDCARD_DIR / model_name;
        m_model = new dl::Model(sd_path.c_str(), fbs::MODEL_LOCATION_IN_SDCARD);
#endif
    }
    m_model->minimize();
    m_image_preprocessor =
        new dl::image::FeatImagePreprocessor(m_model, {127.5, 127.5, 127.5}, {127.5, 127.5, 127.5}, true);
    m_postprocessor = new dl::feat::FeatPostprocessor(m_model);
}

} // namespace human_face_recognition

HumanFaceFeat::HumanFaceFeat(model_type_t model_type, bool lazy_load) : m_model_type(model_type)
{
    m_model = nullptr;
    if (!lazy_load) {
        load_model();
    }
}

HumanFaceFeat::HumanFaceFeat(const char *model_path, bool lazy_load) :
    m_model_type(model_type_t::MFN_S8_V1), m_model_path(model_path ? model_path : "")
{
    m_model = nullptr;
    if (!lazy_load) {
        load_model();
    }
}

void HumanFaceFeat::load_model()
{
    if (!m_model_path.empty()) {
        m_model = new human_face_recognition::MFN(m_model_path.c_str(), true);
        return;
    }
    switch (m_model_type) {
    case model_type_t::MFN_S8_V1:
#if CONFIG_FLASH_HUMAN_FACE_FEAT_MFN_S8_V1 || CONFIG_HUMAN_FACE_FEAT_MODEL_IN_SDCARD
        m_model = new human_face_recognition::MFN("human_face_feat_mfn_s8_v1.espdl");
#else
        ESP_LOGE("human_face_feat", "human_face_feat_mfn_s8_v1 is not selected in menuconfig.");
#endif
        break;
    case model_type_t::MBF_S8_V1:
#if CONFIG_FLASH_HUMAN_FACE_FEAT_MBF_S8_V1 || CONFIG_HUMAN_FACE_FEAT_MODEL_IN_SDCARD
        m_model = new human_face_recognition::MBF("human_face_feat_mbf_s8_v1.espdl");
#else
        ESP_LOGE("human_face_feat", "human_face_feat_mbf_s8_v1 is not selected in menuconfig.");
#endif
        break;
    default:
        ESP_LOGE("human_face_feat", "Unknown model type.");
    }
}

HumanFaceRecognizer::HumanFaceRecognizer(const std::string &db_path,
                                         HumanFaceFeat::model_type_t model_type,
                                         bool lazy_load) :
    m_feat(model_type, lazy_load), m_db_path(db_path), m_thr(0.5), m_top_k(1)
{
    if (lazy_load) {
        m_db = nullptr;
    } else {
        m_db = new dl::recognition::DataBase(m_db_path, m_feat.get_feat_len());
    }
}

HumanFaceRecognizer::HumanFaceRecognizer(const std::string &db_path, const char *feat_model_path, bool lazy_load) :
    m_feat(feat_model_path, lazy_load), m_db_path(db_path), m_thr(0.5), m_top_k(1)
{
    if (lazy_load) {
        m_db = nullptr;
    } else {
        m_db = new dl::recognition::DataBase(m_db_path, m_feat.get_feat_len());
    }
}

HumanFaceRecognizer::~HumanFaceRecognizer()
{
    delete m_db;
}

std::vector<dl::recognition::result_t> HumanFaceRecognizer::recognize(const dl::image::img_t &img,
                                                                      const std::list<dl::detect::result_t> &detect_res)
{
    if (!m_db) {
        m_db = new dl::recognition::DataBase(m_db_path, m_feat.get_feat_len());
    }
    if (detect_res.empty()) {
        ESP_LOGW("HumanFaceRecognizer", "Failed to recognize. No face detected.");
        return {};
    } else if (detect_res.size() == 1) {
        auto feat = m_feat.run(img, detect_res.back().keypoint);
        return m_db->query_feat(feat, m_thr, m_top_k);
    } else {
        auto max_detect_res =
            std::max_element(detect_res.begin(),
                             detect_res.end(),
                             [](const dl::detect::result_t &a, const dl::detect::result_t &b) -> bool {
                                 return a.box_area() < b.box_area();
                             });
        auto feat = m_feat.run(img, max_detect_res->keypoint);
        return m_db->query_feat(feat, m_thr, m_top_k);
    }
}

esp_err_t HumanFaceRecognizer::enroll(const dl::image::img_t &img,
                                      const std::list<dl::detect::result_t> &detect_res,
                                      const char *name,
                                      uint16_t *new_id)
{
    if (!m_db) {
        m_db = new dl::recognition::DataBase(m_db_path, m_feat.get_feat_len());
    }
    if (detect_res.empty()) {
        ESP_LOGW("HumanFaceRecognizer", "Failed to enroll. No face detected.");
        return ESP_FAIL;
    } else if (detect_res.size() == 1) {
        auto feat = m_feat.run(img, detect_res.back().keypoint);
        return m_db->enroll_feat(feat, name, new_id);
    } else {
        auto max_detect_res =
            std::max_element(detect_res.begin(),
                             detect_res.end(),
                             [](const dl::detect::result_t &a, const dl::detect::result_t &b) -> bool {
                                 return a.box_area() < b.box_area();
                             });
        auto feat = m_feat.run(img, max_detect_res->keypoint);
        return m_db->enroll_feat(feat, name, new_id);
    }
}

esp_err_t HumanFaceRecognizer::clear_all_feats()
{
    if (!m_db) {
        m_db = new dl::recognition::DataBase(m_db_path, m_feat.get_feat_len());
    }
    return m_db->clear_all_feats();
}

esp_err_t HumanFaceRecognizer::delete_feat(uint16_t id)
{
    if (!m_db) {
        m_db = new dl::recognition::DataBase(m_db_path, m_feat.get_feat_len());
    }
    return m_db->delete_feat(id);
}

esp_err_t HumanFaceRecognizer::delete_last_feat()
{
    if (!m_db) {
        m_db = new dl::recognition::DataBase(m_db_path, m_feat.get_feat_len());
    }
    return m_db->delete_last_feat();
}

int HumanFaceRecognizer::get_num_feats()
{
    if (!m_db) {
        m_db = new dl::recognition::DataBase(m_db_path, m_feat.get_feat_len());
    }
    return m_db->get_num_feats();
}

void HumanFaceRecognizer::print()
{
    if (!m_db) {
        m_db = new dl::recognition::DataBase(m_db_path, m_feat.get_feat_len());
    }
    m_db->print();
}

HumanFaceFeat *HumanFaceRecognizer::get_feat_model()
{
    return &m_feat;
}
