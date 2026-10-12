################################################################################
#
# libre-clock-sync (EA3HMJ)
#
################################################################################

LIBRE_CLOCK_SYNC_VERSION = 2.0
LIBRE_CLOCK_SYNC_SITE = $(BR2_EXTERNAL_PLUTOSDR_PATH)/package/libre-clock-sync/src
LIBRE_CLOCK_SYNC_SITE_METHOD = local
LIBRE_CLOCK_SYNC_LICENSE = GPL-2.0

$(eval $(kernel-module))
$(eval $(generic-package))
