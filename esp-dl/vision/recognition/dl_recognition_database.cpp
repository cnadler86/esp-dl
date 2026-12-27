#include "dl_recognition_database.hpp"
#include <cstring>

extern "C" {
#include "esp_dl_mpfile_wrapper.h"
}

static const char *TAG = "dl::recognition::DataBase";

namespace dl {
namespace recognition {
DataBase::DataBase(const std::string &db_path, int feat_len) : m_db_path(db_path)
{
    if (esp_dl_mp_isfile(m_db_path.c_str())) {
        load_database_from_storage(feat_len);
    } else {
        create_empty_database_in_storage(feat_len);
    }
}

DataBase::~DataBase()
{
    clear_all_feats_in_memory();
}

esp_err_t DataBase::create_empty_database_in_storage(int feat_len)
{
    ESP_LOGI(TAG, "Creating empty database in storage at location %s with feature len %d.", m_db_path.c_str(), feat_len);
    esp_dl_mp_file_t *f = esp_dl_mp_open(m_db_path.c_str(), "wb");
    if (!f) {
        ESP_LOGE(TAG, "Failed to open db.");
        return ESP_FAIL;
    }
    m_meta.num_feats_total = 0;
    m_meta.num_feats_valid = 0;
    m_meta.feat_len = feat_len;
    int nbytes = esp_dl_mp_write(f, &m_meta, sizeof(database_meta));
    if (nbytes != (int)sizeof(database_meta)) {
        ESP_LOGE(TAG, "Failed to write database meta.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }
    esp_dl_mp_close(f);
    return ESP_OK;
}

esp_err_t DataBase::clear_all_feats()
{
    ESP_RETURN_ON_ERROR(
        create_empty_database_in_storage(m_meta.feat_len), TAG, "Failed to reset db in storage.");
    clear_all_feats_in_memory();
    return ESP_OK;
}

void DataBase::clear_all_feats_in_memory()
{
    for (auto it = m_feats.begin(); it != m_feats.end(); it++) {
        heap_caps_free(it->feat);
    }
    m_feats.clear();
    m_meta.num_feats_total = 0;
    m_meta.num_feats_valid = 0;
}

esp_err_t DataBase::load_database_from_storage(int feat_len)
{
    ESP_LOGI(TAG, "Loading database from storage.");
    clear_all_feats_in_memory();

    if (!esp_dl_mp_isfile(m_db_path.c_str())) {
        ESP_LOGE(TAG, "Database file does not exist: %s", m_db_path.c_str());
        return ESP_FAIL;
    }

    esp_dl_mp_file_t *f = esp_dl_mp_open(m_db_path.c_str(), "rb");
    if (!f) {
        ESP_LOGE(TAG, "Failed to open db.");
        return ESP_FAIL;
    }

    int size = esp_dl_mp_readinto(f, &m_meta, sizeof(database_meta));
    if (size != (int)sizeof(database_meta)) {
        ESP_LOGE(TAG, "Failed to read database meta.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }

    if (feat_len != m_meta.feat_len) {
        ESP_LOGE(TAG, "Feature len in storage does not match feature len in db.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }

    uint16_t id;
    for (int i = 0; i < m_meta.num_feats_total; i++) {
        size = esp_dl_mp_readinto(f, &id, sizeof(uint16_t));
        if (size != (int)sizeof(uint16_t)) {
            ESP_LOGE(TAG, "Failed to read feature id.");
            esp_dl_mp_close(f);
            return ESP_FAIL;
        }

        if (id == 0) {
            if (esp_dl_mp_seek(f, sizeof(float) * m_meta.feat_len + MAX_NAME_LENGTH, ESP_DL_MP_SEEK_CUR) < 0) {
                ESP_LOGE(TAG, "Failed to seek db file.");
                esp_dl_mp_close(f);
                return ESP_FAIL;
            }
            continue;
        }

        float *feat = (float *)heap_caps_malloc(m_meta.feat_len * sizeof(float), MALLOC_CAP_SPIRAM);
        if (!feat) {
            ESP_LOGE(TAG, "Failed to allocate memory for feature data.");
            esp_dl_mp_close(f);
            return ESP_ERR_NO_MEM;
        }
        size = esp_dl_mp_readinto(f, feat, sizeof(float) * m_meta.feat_len);
        if (size != (int)(sizeof(float) * m_meta.feat_len)) {
            ESP_LOGE(TAG, "Failed to read feature data.");
            heap_caps_free(feat);
            esp_dl_mp_close(f);
            return ESP_FAIL;
        }

        char name[MAX_NAME_LENGTH];
        size = esp_dl_mp_readinto(f, name, MAX_NAME_LENGTH);
        if (size != MAX_NAME_LENGTH) {
            ESP_LOGE(TAG, "Failed to read name data.");
            heap_caps_free(feat);
            esp_dl_mp_close(f);
            return ESP_FAIL;
        }
        name[MAX_NAME_LENGTH - 1] = '\0';

        m_feats.emplace_back(id, feat, name);
    }

    if (m_feats.size() != m_meta.num_feats_valid) {
        ESP_LOGE(TAG, "Incorrect valid feature num.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }

    esp_dl_mp_close(f);
    return ESP_OK;
}

esp_err_t DataBase::enroll_feat(TensorBase *feat, const char *name, uint16_t *new_id)
{
    if (feat->dtype != DATA_TYPE_FLOAT) {
        ESP_LOGE(TAG, "Only support float feature.");
        return ESP_FAIL;
    }
    if (feat->size != m_meta.feat_len) {
        ESP_LOGE(TAG, "Feature len to enroll does not match feature len in db.");
        return ESP_FAIL;
    }

    float *feat_copy = (float *)heap_caps_malloc(m_meta.feat_len * sizeof(float), MALLOC_CAP_SPIRAM);
    if (!feat_copy) {
        ESP_LOGE(TAG, "Failed to allocate memory for feature copy.");
        return ESP_ERR_NO_MEM;
    }
    memcpy(feat_copy, feat->data, feat->get_bytes());

    uint16_t id = m_meta.num_feats_total + 1;
    char safe_name[MAX_NAME_LENGTH] = {0};
    if (name) {
        strlcpy(safe_name, name, MAX_NAME_LENGTH);
    }

    m_feats.emplace_back(id, feat_copy, safe_name);
    m_meta.num_feats_total++;
    m_meta.num_feats_valid++;

    if (!esp_dl_mp_isfile(m_db_path.c_str())) {
        if (create_empty_database_in_storage(m_meta.feat_len) != ESP_OK) {
            return ESP_FAIL;
        }
    }

    esp_dl_mp_file_t *f = esp_dl_mp_open(m_db_path.c_str(), "rb+");
    if (!f) {
        ESP_LOGE(TAG, "Failed to open db.");
        return ESP_FAIL;
    }

    int size = esp_dl_mp_write(f, &m_meta, sizeof(database_meta));
    if (size != (int)sizeof(database_meta)) {
        ESP_LOGE(TAG, "Failed to write database meta.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }

    if (esp_dl_mp_seek(f, 0, ESP_DL_MP_SEEK_END) < 0) {
        ESP_LOGE(TAG, "Failed to seek db file.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }

    size = esp_dl_mp_write(f, &m_feats.back().id, sizeof(uint16_t));
    if (size != (int)sizeof(uint16_t)) {
        ESP_LOGE(TAG, "Failed to write feature id.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }

    size = esp_dl_mp_write(f, m_feats.back().feat, sizeof(float) * m_meta.feat_len);
    if (size != (int)(sizeof(float) * m_meta.feat_len)) {
        ESP_LOGE(TAG, "Failed to write feature.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }

    size = esp_dl_mp_write(f, m_feats.back().name, MAX_NAME_LENGTH);
    if (size != MAX_NAME_LENGTH) {
        ESP_LOGE(TAG, "Failed to write name.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }

    esp_dl_mp_close(f);
    if (new_id) {
        *new_id = id;
    }
    return ESP_OK;
}

esp_err_t DataBase::delete_feat(uint16_t id)
{
    bool invalid_id = true;
    for (auto it = m_feats.begin(); it != m_feats.end();) {
        if (it->id != id) {
            it++;
        } else {
            heap_caps_free(it->feat);
            it = m_feats.erase(it);
            m_meta.num_feats_valid--;
            invalid_id = false;
            break;
        }
    }
    if (invalid_id) {
        ESP_LOGW(TAG, "Invalid id to delete.");
        return ESP_FAIL;
    }

    if (!esp_dl_mp_isfile(m_db_path.c_str())) {
        ESP_LOGE(TAG, "Database file missing.");
        return ESP_FAIL;
    }

    esp_dl_mp_file_t *f = esp_dl_mp_open(m_db_path.c_str(), "rb+");
    if (!f) {
        ESP_LOGE(TAG, "Failed to open db.");
        return ESP_FAIL;
    }

    long int offset =
        sizeof(database_meta) + (sizeof(uint16_t) + sizeof(float) * m_meta.feat_len + MAX_NAME_LENGTH) * (id - 1);
    uint16_t id_invalid = 0;
    if (esp_dl_mp_seek(f, offset, ESP_DL_MP_SEEK_SET) < 0) {
        ESP_LOGE(TAG, "Failed to seek db file.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }

    int size = esp_dl_mp_write(f, &id_invalid, sizeof(uint16_t));
    if (size != (int)sizeof(uint16_t)) {
        ESP_LOGE(TAG, "Failed to write feature id.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }

    offset = sizeof(uint16_t);
    if (esp_dl_mp_seek(f, offset, ESP_DL_MP_SEEK_SET) < 0) {
        ESP_LOGE(TAG, "Failed to seek db file.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }

    size = esp_dl_mp_write(f, &m_meta.num_feats_valid, sizeof(uint16_t));
    if (size != (int)sizeof(uint16_t)) {
        ESP_LOGE(TAG, "Failed to write valid feature num.");
        esp_dl_mp_close(f);
        return ESP_FAIL;
    }

    esp_dl_mp_close(f);
    return ESP_OK;
}

esp_err_t DataBase::delete_last_feat()
{
    if (m_feats.empty()) {
        ESP_LOGW(TAG, "Empty db, nothing to delete");
        return ESP_FAIL;
    }
    uint16_t id = m_feats.back().id;
    return delete_feat(id);
}

float DataBase::cal_similarity(float *feat1, float *feat2)
{
    float sum = 0;
    for (int i = 0; i < m_meta.feat_len; i++) {
        sum += feat1[i] * feat2[i];
    }
    return sum;
}

std::vector<result_t> DataBase::query_feat(TensorBase *feat, float thr, int top_k)
{
    if (top_k < 1) {
        ESP_LOGW(TAG, "Top_k should be greater than 0.");
        return {};
    }
    std::vector<result_t> results;
    float sim;
    for (auto it = m_feats.begin(); it != m_feats.end(); it++) {
        sim = cal_similarity(it->feat, (float *)feat->data);
        if (sim <= thr) {
            continue;
        }
        results.emplace_back(it->id, sim, it->name);
    }
    std::sort(results.begin(), results.end(), [](const result_t &a, const result_t &b) -> bool {
        return a.similarity > b.similarity;
    });
    if (results.size() > top_k) {
        results.resize(top_k);
    }
    return results;
}

const char *DataBase::get_name(uint16_t id)
{
    for (const auto &feat : m_feats) {
        if (feat.id == id) {
            return feat.name;
        }
    }
    return "";
}

void DataBase::print()
{
    esp_dl_mp_printf(esp_dl_mp_plat_print, "\n");
    esp_dl_mp_printf(esp_dl_mp_plat_print, "[Database Info]\n");
    esp_dl_mp_printf(esp_dl_mp_plat_print,
                     "Total faces: %d, Valid faces: %d\n\n",
                     m_meta.num_feats_total,
                     m_meta.num_feats_valid);

    if (!m_feats.empty()) {
        esp_dl_mp_printf(esp_dl_mp_plat_print, "ID  | Name\n");
        esp_dl_mp_printf(esp_dl_mp_plat_print, "----+--------------------------------\n");
        for (const auto &feat : m_feats) {
            esp_dl_mp_printf(esp_dl_mp_plat_print, "%-3d | %s\n", feat.id, feat.name[0] != '\0' ? feat.name : "<no name>");
        }
    }
    esp_dl_mp_printf(esp_dl_mp_plat_print, "\n");
}

} // namespace recognition
} // namespace dl
