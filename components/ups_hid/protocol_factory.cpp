#include "protocol_factory.h"
#include "ups_hid.h"
#include "protocol_apc.h"
#include "protocol_cyberpower.h"
#include "protocol_powercom.h"
#include "protocol_mge.h"
#include "protocol_liebert.h"
#include "protocol_generic.h"
#include "esphome/core/log.h"
#include <algorithm>

namespace esphome {
namespace ups_hid {

static const char *const FACTORY_TAG = "ups_hid.factory";

// Static registry implementations
std::unordered_map<uint16_t, std::vector<ProtocolFactory::ProtocolInfo>>& 
ProtocolFactory::get_vendor_registry() {
    static std::unordered_map<uint16_t, std::vector<ProtocolInfo>> vendor_registry;
    return vendor_registry;
}

std::vector<ProtocolFactory::ProtocolInfo>& 
ProtocolFactory::get_fallback_registry() {
    static std::vector<ProtocolInfo> fallback_registry;
    return fallback_registry;
}

void ProtocolFactory::ensure_initialized() {
    // Registries are initialized on first access due to static storage
    // This function exists for explicit initialization if needed
    static bool initialized = false;
    if (!initialized) {
        // Mark first so the registration helpers do not recurse.
        initialized = true;

        auto add_vendor = [](uint16_t vendor_id, const char *name, const char *description, int priority,
                             CreatorFunc creator) {
            ProtocolInfo info;
            info.creator = std::move(creator);
            info.name = name;
            info.description = description;
            info.supported_vendors = {vendor_id};
            info.priority = priority;
            register_protocol_for_vendor(vendor_id, info);
        };

        add_vendor(0x051D, "APC HID Protocol",
                   "APC Back-UPS and Smart-UPS HID protocol implementation", 100,
                   [](UpsHidComponent *parent) -> std::unique_ptr<UpsProtocolBase> {
                       return std::unique_ptr<UpsProtocolBase>(new ApcHidProtocol(parent));
                   });
        add_vendor(0x0764, "CyberPower HID Protocol",
                   "CyberPower CP series HID protocol implementation", 100,
                   [](UpsHidComponent *parent) -> std::unique_ptr<UpsProtocolBase> {
                       return std::unique_ptr<UpsProtocolBase>(new CyberPowerProtocol(parent));
                   });
        add_vendor(0x0D9F, "PowerCOM HID",
                   "PowerCOM WOW series UPS protocol with HID support", 80,
                   [](UpsHidComponent *parent) -> std::unique_ptr<UpsProtocolBase> {
                       return std::unique_ptr<UpsProtocolBase>(new PowercomHidProtocol(parent));
                   });
        add_vendor(0x0463, "MGE HID Protocol",
                   "MGE/Eaton HID protocol for SANTAK TG-BOX and compatible UPS models", 100,
                   [](UpsHidComponent *parent) -> std::unique_ptr<UpsProtocolBase> {
                       return std::unique_ptr<UpsProtocolBase>(new MgeHidProtocol(parent));
                   });
        add_vendor(0x06DA, "Phoenixtec/Liebert HID Protocol",
                   "Phoenixtec/Liebert HID protocol for SANTAK Orando and compatible UPS models", 100,
                   [](UpsHidComponent *parent) -> std::unique_ptr<UpsProtocolBase> {
                       return std::unique_ptr<UpsProtocolBase>(new LiebertHidProtocol(parent));
                   });

        ProtocolInfo fallback;
        fallback.creator = [](UpsHidComponent *parent) -> std::unique_ptr<UpsProtocolBase> {
            return std::unique_ptr<UpsProtocolBase>(new GenericHidProtocol(parent));
        };
        fallback.name = "Generic HID Protocol";
        fallback.description = "Universal HID protocol fallback for unknown UPS vendors";
        fallback.supported_vendors = {};
        fallback.priority = 10;
        register_fallback_protocol(fallback);

        ESP_LOGD(FACTORY_TAG, "Protocol factory registries initialized with built-in protocols");
    }
}

void ProtocolFactory::register_protocol_for_vendor(uint16_t vendor_id, 
                                                  const ProtocolInfo& info) {
    ensure_initialized();
    
    auto& registry = get_vendor_registry();
    registry[vendor_id].push_back(info);
    
    // Sort by priority (higher first)
    std::sort(registry[vendor_id].begin(), registry[vendor_id].end(),
              [](const ProtocolInfo& a, const ProtocolInfo& b) {
                  return a.priority > b.priority;
              });
    
    ESP_LOGI(FACTORY_TAG, "Registered protocol '%s' for vendor 0x%04X (priority %d)", 
             info.name.c_str(), vendor_id, info.priority);
}

void ProtocolFactory::register_fallback_protocol(const ProtocolInfo& info) {
    ensure_initialized();
    
    auto& registry = get_fallback_registry();
    registry.push_back(info);
    
    // Sort by priority (higher first)
    std::sort(registry.begin(), registry.end(),
              [](const ProtocolInfo& a, const ProtocolInfo& b) {
                  return a.priority > b.priority;
              });
    
    ESP_LOGI(FACTORY_TAG, "Registered fallback protocol '%s' (priority %d)", 
             info.name.c_str(), info.priority);
}

std::unique_ptr<UpsProtocolBase> 
ProtocolFactory::create_for_vendor(uint16_t vendor_id, UpsHidComponent* parent) {
    ensure_initialized();
    
    if (!parent) {
        ESP_LOGE(FACTORY_TAG, "Cannot create protocol with null parent component");
        return nullptr;
    }
    
    // Try vendor-specific protocols first
    auto& vendor_registry = get_vendor_registry();
    auto vendor_it = vendor_registry.find(vendor_id);
    
    if (vendor_it != vendor_registry.end()) {
        ESP_LOGD(FACTORY_TAG, "Found %zu vendor-specific protocols for 0x%04X", 
                 vendor_it->second.size(), vendor_id);
        
        for (const auto& info : vendor_it->second) {
            ESP_LOGD(FACTORY_TAG, "Trying vendor protocol '%s' for 0x%04X", 
                     info.name.c_str(), vendor_id);
            
            auto protocol = info.creator(parent);
            if (protocol && protocol->detect()) {
                ESP_LOGI(FACTORY_TAG, "Successfully created protocol '%s' for vendor 0x%04X", 
                         info.name.c_str(), vendor_id);
                return protocol;
            }
        }
    }
    
    // Try fallback protocols
    auto& fallback_registry = get_fallback_registry();
    ESP_LOGD(FACTORY_TAG, "Trying %zu fallback protocols for vendor 0x%04X", 
             fallback_registry.size(), vendor_id);
    
    for (const auto& info : fallback_registry) {
        ESP_LOGD(FACTORY_TAG, "Trying fallback protocol '%s' for 0x%04X", 
                 info.name.c_str(), vendor_id);
        
        auto protocol = info.creator(parent);
        if (protocol && protocol->detect()) {
            ESP_LOGI(FACTORY_TAG, "Successfully created fallback protocol '%s' for vendor 0x%04X", 
                     info.name.c_str(), vendor_id);
            return protocol;
        }
    }
    
    ESP_LOGW(FACTORY_TAG, "No suitable protocol found for vendor 0x%04X", vendor_id);
    return nullptr;
}

std::vector<ProtocolFactory::ProtocolInfo> 
ProtocolFactory::get_protocols_for_vendor(uint16_t vendor_id) {
    ensure_initialized();
    
    std::vector<ProtocolInfo> protocols;
    
    // Add vendor-specific protocols first
    auto& vendor_registry = get_vendor_registry();
    auto vendor_it = vendor_registry.find(vendor_id);
    
    if (vendor_it != vendor_registry.end()) {
        for (const auto& info : vendor_it->second) {
            protocols.push_back(info);
        }
    }
    
    // Add fallback protocols
    auto& fallback_registry = get_fallback_registry();
    for (const auto& info : fallback_registry) {
        protocols.push_back(info);
    }
    
    return protocols;
}

std::vector<std::pair<uint16_t, ProtocolFactory::ProtocolInfo>> 
ProtocolFactory::get_all_protocols() {
    ensure_initialized();
    
    std::vector<std::pair<uint16_t, ProtocolInfo>> all_protocols;
    
    // Add vendor-specific protocols
    auto& vendor_registry = get_vendor_registry();
    for (const auto& vendor_pair : vendor_registry) {
        uint16_t vendor_id = vendor_pair.first;
        for (const auto& info : vendor_pair.second) {
            all_protocols.emplace_back(vendor_id, info);
        }
    }
    
    // Add fallback protocols (use 0x0000 as special vendor ID for fallbacks)
    auto& fallback_registry = get_fallback_registry();
    for (const auto& info : fallback_registry) {
        all_protocols.emplace_back(0x0000, info);
    }
    
    return all_protocols;
}

bool ProtocolFactory::has_vendor_support(uint16_t vendor_id) {
    ensure_initialized();
    
    auto& vendor_registry = get_vendor_registry();
    auto it = vendor_registry.find(vendor_id);
    
    // Has support if vendor-specific protocols exist OR fallback protocols exist
    bool has_vendor_specific = (it != vendor_registry.end() && !it->second.empty());
    bool has_fallback = !get_fallback_registry().empty();
    
    return has_vendor_specific || has_fallback;
}

std::unique_ptr<UpsProtocolBase> 
ProtocolFactory::create_by_name(const std::string& protocol_name, UpsHidComponent* parent) {
    ensure_initialized();
    
    if (!parent) {
        ESP_LOGE(FACTORY_TAG, "Cannot create protocol with null parent component");
        return nullptr;
    }
    
    ESP_LOGD(FACTORY_TAG, "Creating protocol by name: %s", protocol_name.c_str());
    
    // Search through all registered protocols to find one with matching name
    auto& vendor_registry = get_vendor_registry();
    for (const auto& vendor_pair : vendor_registry) {
        for (const auto& info : vendor_pair.second) {
            // Match protocol name (case-insensitive)
            std::string info_name_lower = info.name;
            std::string protocol_name_lower = protocol_name;
            std::transform(info_name_lower.begin(), info_name_lower.end(), info_name_lower.begin(), ::tolower);
            std::transform(protocol_name_lower.begin(), protocol_name_lower.end(), protocol_name_lower.begin(), ::tolower);
            
            if (info_name_lower.find(protocol_name_lower) != std::string::npos) {
                ESP_LOGD(FACTORY_TAG, "Found matching protocol '%s' for name '%s'", 
                         info.name.c_str(), protocol_name.c_str());
                auto protocol = info.creator(parent);
                if (protocol) {
                    ESP_LOGI(FACTORY_TAG, "Successfully created protocol '%s' by name", 
                             protocol->get_protocol_name().c_str());
                    return protocol;
                }
            }
        }
    }
    
    // Search through fallback protocols
    auto& fallback_registry = get_fallback_registry();
    for (const auto& info : fallback_registry) {
        std::string info_name_lower = info.name;
        std::string protocol_name_lower = protocol_name;
        std::transform(info_name_lower.begin(), info_name_lower.end(), info_name_lower.begin(), ::tolower);
        std::transform(protocol_name_lower.begin(), protocol_name_lower.end(), protocol_name_lower.begin(), ::tolower);
        
        if (info_name_lower.find(protocol_name_lower) != std::string::npos) {
            ESP_LOGD(FACTORY_TAG, "Found matching fallback protocol '%s' for name '%s'", 
                     info.name.c_str(), protocol_name.c_str());
            auto protocol = info.creator(parent);
            if (protocol) {
                ESP_LOGI(FACTORY_TAG, "Successfully created fallback protocol '%s' by name", 
                         protocol->get_protocol_name().c_str());
                return protocol;
            }
        }
    }
    
    ESP_LOGE(FACTORY_TAG, "No protocol found with name containing '%s'", protocol_name.c_str());
    return nullptr;
}

} // namespace ups_hid
} // namespace esphome