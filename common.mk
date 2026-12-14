# Shared build facts for the main and test makefiles, included by both so the
# framework list and the object list cannot drift apart. Including makefiles
# must define SRC before including this file.
LIBS = -framework Carbon \
       -framework ApplicationServices \
       -framework AppKit \
       -framework QuartzCore \
       -framework CoreAudio \
       -framework CoreWLAN \
       -framework CoreVideo \
       -framework IOKit \
       -F/System/Library/PrivateFrameworks \
       -framework SkyLight \
       -framework DisplayServices \
       -framework MediaRemote

# Derived, not enumerated: every src/*.c except sketchybar.c (the main
# binary compiles it separately; the tests link their own mains instead),
# plus every src/*.m. Link order is irrelevant for plain objects.
_OBJ = $(patsubst %.c,%.o,$(filter-out sketchybar.c,$(notdir $(wildcard $(SRC)/*.c)))) $(patsubst %.m,%.om,$(notdir $(wildcard $(SRC)/*.m)))

# Any header edit must rebuild every object, or incremental builds link
# stale ones. Wildcards cover headers in src/ and src/misc/, including
# headers without a matching source.
HEADERS = $(wildcard $(SRC)/*.h) $(wildcard $(SRC)/*/*.h)
