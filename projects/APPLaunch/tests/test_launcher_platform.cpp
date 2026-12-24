/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "launcher_platform.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace {

struct TempDir {
    std::string path;

    TempDir()
    {
        char pattern[] = "/tmp/applaunch-platform-test-XXXXXX";
        char *created = ::mkdtemp(pattern);
        assert(created != nullptr);
        path = created;
    }

    ~TempDir()
    {
        if (!path.empty()) {
            const std::string command = "rm -rf -- '" + path + "'";
            (void)std::system(command.c_str());
        }
    }
};

bool write_regular(const std::string &file_path, const std::string &content,
                   mode_t mode = 0644)
{
    std::ofstream output(file_path, std::ios::binary | std::ios::trunc);
    if (!output) return false;
    output.write(content.data(), static_cast<std::streamsize>(content.size()));
    output.close();
    return output.good() && ::chmod(file_path.c_str(), mode) == 0;
}

launcher_platform::ProductMarkerPolicy current_user_policy()
{
    launcher_platform::ProductMarkerPolicy policy;
    policy.owner = static_cast<uid_t>(::geteuid());
    policy.group = static_cast<gid_t>(::getegid());
    policy.mode = 0644;
    return policy;
}

} // namespace

int main()
{
    std::string decoded;
    assert(launcher_platform::decode_field("normal.desktop", decoded));
    assert(decoded == "normal.desktop");
    assert(launcher_platform::decode_field("tab%09line%0Apercent%25.desktop", decoded));
    assert(decoded == "tab\tline\npercent%.desktop");
    assert(!launcher_platform::decode_field("bad%", decoded));
    assert(!launcher_platform::decode_field("bad%XZ", decoded));

    using launcher_platform::ProductMarkerPolicy;
    using launcher_platform::ProductPlatform;
    using launcher_platform::ProductPlatformInspection;
    using launcher_platform::ProductPlatformPolicy;

    // Root-only marker metadata is verified separately from the real
    // temporary files, because the unit tests run as an unprivileged user.
    assert(launcher_platform::product_marker_metadata_valid(0, 0, S_IFREG | 0644));
    assert(!launcher_platform::product_marker_metadata_valid(1000, 0, S_IFREG | 0644));
    assert(!launcher_platform::product_marker_metadata_valid(0, 1000, S_IFREG | 0644));
    assert(!launcher_platform::product_marker_metadata_valid(0, 0, S_IFREG | 0664));
    assert(!launcher_platform::product_marker_metadata_valid(0, 0, S_IFREG | 0600));
    assert(!launcher_platform::product_marker_metadata_valid(0, 0, S_IFREG | 4644));
    ProductMarkerPolicy custom_policy = current_user_policy();
    assert(launcher_platform::product_marker_metadata_valid(
        static_cast<uid_t>(::geteuid()), static_cast<gid_t>(::getegid()),
        S_IFREG | 0644, custom_policy));

    // Marker content must be the exact single line "cardputerq" (an optional
    // single trailing newline is accepted).
    assert(launcher_platform::product_marker_content_valid("cardputerq"));
    assert(launcher_platform::product_marker_content_valid("cardputerq\n"));
    assert(!launcher_platform::product_marker_content_valid(""));
    assert(!launcher_platform::product_marker_content_valid("cardputerq\r\n"));
    assert(!launcher_platform::product_marker_content_valid("cardputerq "));
    assert(!launcher_platform::product_marker_content_valid("cardputerq\n\n"));
    assert(!launcher_platform::product_marker_content_valid("CardputerQ\n"));
    assert(!launcher_platform::product_marker_content_valid("cardputerzero\n"));
    assert(!launcher_platform::product_marker_content_valid("cardputerq\nextra\n"));
    assert(!launcher_platform::product_marker_content_valid(std::string("cardputerq\0", 11)));

    const ProductMarkerPolicy policy = current_user_policy();

    // Missing marker and no buildinfo keeps the CardputerZero default.
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        const std::string buildinfo = dir.path + "/buildinfo";
        const ProductPlatformInspection inspection =
            launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(inspection.platform == ProductPlatform::CardputerZero);
        assert(inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(inspection.reason == "platform-default");
        assert(!inspection.marker_present);
        assert(!inspection.marker_secure);
        assert(!inspection.buildinfo_checked);
        assert(!launcher_platform::product_is_cardputerq(marker, buildinfo, policy));
        assert(launcher_platform::product_platform_allows_zero_auto(inspection.policy));
        assert(!launcher_platform::product_platform_requires_q_safety(inspection.policy));
        assert(!launcher_platform::product_platform_is_fail_closed(inspection.policy));
        assert(!launcher_platform::product_platform_locks_in_app_updates(inspection.policy));
        std::string ignored;
        assert(!launcher_platform::product_platform_log_issue_once(inspection, &ignored));
    }

    // A valid marker is only accepted with strict root metadata (for temp
    // paths, the test policy stands in for root).
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        const std::string buildinfo = dir.path + "/buildinfo";
        assert(write_regular(marker, "cardputerq\n"));

        const ProductPlatformInspection default_policy =
            launcher_platform::inspect_product_platform(marker, buildinfo);
        assert(default_policy.marker_present);
        assert(!default_policy.marker_secure);
        assert(default_policy.platform == ProductPlatform::Invalid);
        assert(default_policy.policy == ProductPlatformPolicy::FailClosed);
        assert(default_policy.reason == "marker-invalid-owner-or-mode");
        assert(!launcher_platform::product_platform_allows_zero_auto(default_policy.policy));
        assert(launcher_platform::product_platform_requires_q_safety(default_policy.policy));
        assert(launcher_platform::product_platform_is_fail_closed(default_policy.policy));
        assert(launcher_platform::product_platform_locks_in_app_updates(default_policy.policy));
        assert(!launcher_platform::product_is_cardputerq(marker, buildinfo));

        const ProductPlatformInspection inspection =
            launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(inspection.platform == ProductPlatform::CardputerQ);
        assert(inspection.policy == ProductPlatformPolicy::CardputerQ);
        assert(inspection.reason == "platform-marker");
        assert(inspection.marker_present);
        assert(inspection.marker_secure);
        assert(inspection.marker_content_valid);
        assert(!launcher_platform::product_platform_allows_zero_auto(inspection.policy));
        assert(launcher_platform::product_platform_requires_q_safety(inspection.policy));
        assert(!launcher_platform::product_platform_is_fail_closed(inspection.policy));
        assert(launcher_platform::product_platform_locks_in_app_updates(inspection.policy));
        assert(launcher_platform::product_is_cardputerq(marker, buildinfo, policy));
        assert(!launcher_platform::product_is_cardputerq(marker, buildinfo));

        // No trailing newline is accepted as well.
        assert(write_regular(marker, "cardputerq"));
        assert(launcher_platform::product_is_cardputerq(marker, buildinfo, policy));
    }

    // Symlinks, directories, wrong content, wrong mode and wrong ownership are
    // all invalid and never fall back to buildinfo.
    {
        TempDir dir;
        const std::string target = dir.path + "/target";
        const std::string marker = dir.path + "/platform";
        assert(write_regular(target, "cardputerq\n"));
        assert(::symlink(target.c_str(), marker.c_str()) == 0);
        const auto inspection =
            launcher_platform::inspect_product_platform(marker, "", policy);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "marker-invalid-symlink");
        assert(!launcher_platform::product_is_cardputerq(marker, "", policy));
    }
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        assert(::mkdir(marker.c_str(), 0700) == 0);
        const auto inspection =
            launcher_platform::inspect_product_platform(marker, "", policy);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "marker-invalid-not-regular");
    }
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        assert(write_regular(marker, "cardputerzero\n"));
        auto inspection = launcher_platform::inspect_product_platform(marker, "", policy);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "marker-invalid-content");
        assert(write_regular(marker, "cardputerq\r\n"));
        inspection = launcher_platform::inspect_product_platform(marker, "", policy);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "marker-invalid-content");
        assert(write_regular(marker, "cardputerq\n", 0600));
        inspection = launcher_platform::inspect_product_platform(marker, "", policy);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.reason == "marker-invalid-owner-or-mode");
        assert(write_regular(marker, "cardputerq\n", 0666));
        inspection = launcher_platform::inspect_product_platform(marker, "", policy);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.reason == "marker-invalid-owner-or-mode");
    }
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        assert(write_regular(marker, "cardputerq\n"));
        ProductMarkerPolicy wrong_owner = policy;
        wrong_owner.owner = static_cast<uid_t>(::geteuid() + 1);
        auto inspection = launcher_platform::inspect_product_platform(marker, "", wrong_owner);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "marker-invalid-owner-or-mode");
        ProductMarkerPolicy wrong_group = policy;
        wrong_group.group = static_cast<gid_t>(::getegid() + 1);
        inspection = launcher_platform::inspect_product_platform(marker, "", wrong_group);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.reason == "marker-invalid-owner-or-mode");
    }
    {
        TempDir dir;
        const std::string parent = dir.path + "/applaunch";
        const std::string marker = parent + "/platform";
        assert(::mkdir(parent.c_str(), 0700) == 0);
        assert(write_regular(marker, "cardputerq\n"));
        assert(::chmod(parent.c_str(), 0777) == 0);
        auto inspection = launcher_platform::inspect_product_platform(marker, "", policy);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "marker-invalid-parent-directory");
        assert(::chmod(parent.c_str(), 0755) == 0);
        inspection = launcher_platform::inspect_product_platform(marker, "", policy);
        assert(inspection.platform == ProductPlatform::CardputerQ);
        assert(inspection.reason == "platform-marker");
    }
    {
        // A dangling symlink is still a present, invalid marker.
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        assert(::symlink("/nonexistent/applaunch/platform", marker.c_str()) == 0);
        const auto inspection =
            launcher_platform::inspect_product_platform(marker, "", policy);
        assert(inspection.marker_present);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "marker-invalid-symlink");
    }

    // Older UNO Q images without a marker are recognised only from trusted
    // UNO Q buildinfo provenance.
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        const std::string buildinfo = dir.path + "/buildinfo";
        assert(write_regular(buildinfo,
                             "PRODUCT=unoq-product\n"
                             "UPSTREAM_VERSION=20261109-806\n"
                             "PIPELINE=unoq-image-pipeline\n"
                             "LAUNCHER_VERSION=0.6.111+cpq.59c73f5\n"));
        const auto inspection =
            launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(inspection.platform == ProductPlatform::LegacyCardputerQ);
        assert(inspection.policy == ProductPlatformPolicy::CardputerQ);
        assert(inspection.reason == "platform-buildinfo-fallback");
        assert(inspection.buildinfo_used);
        assert(inspection.buildinfo_secure);
        assert(!inspection.marker_present);
        assert(launcher_platform::product_platform_locks_in_app_updates(inspection.policy));
        assert(launcher_platform::product_is_cardputerq(marker, buildinfo, policy));

        assert(write_regular(buildinfo, "CPQ_COMMIT=ccc84b6392e4\n"));
        assert(launcher_platform::product_is_cardputerq(marker, buildinfo, policy));

        // CRLF buildinfo lines are normalised the same way as the shell
        // parser, and values are taken after the first '=' only.
        assert(write_regular(buildinfo,
                             "PRODUCT=unoq-product\r\n"
                             "PIPELINE=unoq-image-pipeline\r\n"
                             "CPQ_PATCHES=a=b\r\n"));
        const auto crlf_inspection =
            launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(crlf_inspection.platform == ProductPlatform::LegacyCardputerQ);
        assert(crlf_inspection.policy == ProductPlatformPolicy::CardputerQ);
        assert(crlf_inspection.reason == "platform-buildinfo-fallback");
        assert(launcher_platform::product_is_cardputerq(marker, buildinfo, policy));

        // A value only matches when the complete value after the first '='
        // matches; trailing text cannot smuggle in provenance.
        assert(write_regular(buildinfo, "PRODUCT=other=unoq-product\r\n"));
        assert(launcher_platform::inspect_product_platform(marker, buildinfo, policy).platform ==
               ProductPlatform::CardputerZero);

        // An unrelated buildinfo is not Q provenance.
        assert(write_regular(buildinfo,
                             "LAUNCHER_VERSION=0.6.111+cpq.59c73f5\n"
                             "PRODUCT=some-other-product\n"));
        auto ignored_inspection =
            launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(ignored_inspection.platform == ProductPlatform::CardputerZero);
        assert(ignored_inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(ignored_inspection.reason == "platform-buildinfo-ignored");
        assert(!launcher_platform::product_is_cardputerq(marker, buildinfo, policy));

        // Conflicting evidence without any Q provenance still defaults to Zero.
        assert(write_regular(buildinfo,
                             "PRODUCT=cardputerzero\r\n"
                             "PIPELINE=pi-gen\r\n"));
        ignored_inspection =
            launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(ignored_inspection.platform == ProductPlatform::CardputerZero);
        assert(ignored_inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(ignored_inspection.reason == "platform-buildinfo-ignored");

        // Q provenance combined with conflicting trusted evidence fails closed.
        assert(write_regular(buildinfo,
                             "CPQ_COMMIT=abc123\r\n"
                             "PIPELINE=pi-gen\r\n"));
        const auto conflict_inspection =
            launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(conflict_inspection.platform == ProductPlatform::Invalid);
        assert(conflict_inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(conflict_inspection.reason == "buildinfo-conflict");
        assert(!launcher_platform::product_is_cardputerq(marker, buildinfo, policy));

        // Insecure buildinfo is ignored.
        assert(write_regular(buildinfo, "PIPELINE=unoq-image-pipeline\n", 0666));
        assert(!launcher_platform::product_is_cardputerq(marker, buildinfo, policy));
        assert(launcher_platform::inspect_product_platform(marker, buildinfo, policy).reason ==
               "platform-buildinfo-ignored");
        assert(write_regular(buildinfo, "PIPELINE=unoq-image-pipeline\n"));
        assert(::symlink(buildinfo.c_str(), (dir.path + "/buildinfo.link").c_str()) == 0);
        assert(!launcher_platform::product_is_cardputerq(
            marker, dir.path + "/buildinfo.link", policy));
        assert(launcher_platform::inspect_product_platform(
                   marker, dir.path + "/buildinfo.link", policy).reason ==
               "platform-buildinfo-ignored");
    }

    // An invalid marker never falls back to buildinfo.
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        const std::string buildinfo = dir.path + "/buildinfo";
        assert(write_regular(marker, "cardputerzero\n"));
        assert(write_regular(buildinfo, "PIPELINE=unoq-image-pipeline\n"));
        const auto inspection =
            launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "marker-invalid-content");
        assert(!inspection.buildinfo_checked);
    }

    // Conflicting trusted buildinfo with a Q marker is rejected rather than
    // silently trusted.
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        const std::string buildinfo = dir.path + "/buildinfo";
        assert(write_regular(marker, "cardputerq\n"));
        assert(write_regular(buildinfo, "PRODUCT=cardputerzero\n"));
        auto inspection =
            launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(inspection.conflict);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "buildinfo-conflict");
        assert(!launcher_platform::product_is_cardputerq(marker, buildinfo, policy));

        assert(write_regular(buildinfo, "PIPELINE=pi-gen\n"));
        inspection = launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(inspection.conflict);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "buildinfo-conflict");

        // CRLF/case variants of conflicting evidence are also caught.
        assert(write_regular(buildinfo, "PRODUCT=CardputerZero-Lite\r\n"));
        inspection = launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(inspection.conflict);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.reason == "buildinfo-conflict");

        // Matching Q provenance does not conflict.
        assert(write_regular(buildinfo,
                             "PRODUCT=unoq-product\nPIPELINE=unoq-image-pipeline\n"));
        inspection = launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(!inspection.conflict);
        assert(inspection.platform == ProductPlatform::CardputerQ);
        assert(inspection.policy == ProductPlatformPolicy::CardputerQ);
        assert(inspection.reason == "platform-marker");

        // Matching Q provenance with CRLF and '=' in a CPQ value is accepted.
        assert(write_regular(buildinfo,
                             "PRODUCT=unoq-product\r\n"
                             "PIPELINE=unoq-image-pipeline\r\n"
                             "CPQ_PATCHES=a=b\r\n"));
        inspection = launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(!inspection.conflict);
        assert(inspection.platform == ProductPlatform::CardputerQ);

        // Untrusted buildinfo cannot create a conflict.
        assert(write_regular(buildinfo, "PRODUCT=cardputerzero\n", 0666));
        inspection = launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(!inspection.conflict);
        assert(inspection.platform == ProductPlatform::CardputerQ);
    }

    // Parent directory verification can be disabled explicitly for callers
    // using an isolated path whose parent is not root-owned.
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        assert(write_regular(marker, "cardputerq\n"));
        ProductMarkerPolicy parent_policy = policy;
        parent_policy.verify_parent_directory = false;
        assert(launcher_platform::inspect_product_platform(marker, "", parent_policy).platform ==
               ProductPlatform::CardputerQ);
    }

    // Fail-closed decisions log their fixed reason once per process.
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        const std::string buildinfo = dir.path + "/buildinfo";
        assert(write_regular(marker, "cardputerq\n"));
        assert(write_regular(buildinfo, "PRODUCT=cardputerzero\r\n"));
        const auto inspection =
            launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(inspection.platform == ProductPlatform::Invalid);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "buildinfo-conflict");
        std::string message;
        assert(launcher_platform::product_platform_log_issue_once(inspection, &message));
        assert(message.find("buildinfo-conflict") != std::string::npos);
        assert(message.find("failing closed") != std::string::npos);
        assert(!launcher_platform::product_platform_log_issue_once(inspection, &message));
    }

    return 0;
}
