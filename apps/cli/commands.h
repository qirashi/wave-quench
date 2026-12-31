#pragma once

// The commands of wave-quench-cli, a file each; main.cpp runs them.

#include "options.h"

#include "core/workspace.h"

namespace wq::cli {

int properties(wq::Workspace& workspace, const Options& options);
int info(const wq::Workspace& workspace);
int events(const wq::Workspace& workspace);
int search(const wq::Workspace& workspace, const Options& options);
int check(const Options& options);
int refs(const wq::Workspace& workspace, const Options& options);
int check_streamed(const wq::Workspace& workspace);
int merge_report_names(const Options& options);
int find(const Options& options);
int fnv(const Options& options);
int extract(const wq::Workspace& workspace, const Options& options);
int replace(wq::Workspace& workspace, const Options& options);
int variant(wq::Workspace& workspace, const Options& options);
int encode(const wq::Workspace& workspace, const Options& options);
int dump(const wq::Workspace& workspace, const Options& options);
int wav(const wq::Workspace& workspace, const Options& options);
int project(const wq::Workspace& workspace, const Options& options);
int convert(const Options& options);
int apply(const Options& options);
int xorpad(const Options& options);

}  // namespace wq::cli
