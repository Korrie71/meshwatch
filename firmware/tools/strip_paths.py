# Keep local folder names (and so user names) out of the published binaries.
import os
Import("env")
home = os.path.expanduser("~")
flags = ["-ffile-prefix-map=%s=." % env.subst("$PROJECT_DIR"), "-ffile-prefix-map=%s=~" % home]
env.Append(CCFLAGS=flags, ASFLAGS=flags)
