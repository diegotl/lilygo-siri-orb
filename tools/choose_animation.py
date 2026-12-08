# Default PlatformIO env: stops a plain `pio run` and asks for an animation.
Import("env")

print(
    "\nChoose an animation to build and flash:\n\n"
    "  pio run -e siri-27 -t upload\n"
    "  pio run -e siri-26 -t upload\n"
    "  pio run -e siri-6 -t upload\n"
)
env.Exit(1)
